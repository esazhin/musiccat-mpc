// SPDX-License-Identifier: MIT
// Web server loop and LAN address lookup adapted from mpc-vst-liminal-amp engine/tone3000.cpp (MIT)
#include "app.h"
#include "page_logo.h"
#include "drives.h"
#include "http.h"
#include "mpc_resources.h"
#include "syncer.h"
#include "util.h"
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace mcs {

static const int kPorts = 8;
static const int kPageIdleSeconds = 900;

static std::string env_or(const char* k, const std::string& d) {
  const char* v = getenv(k);
  return (v && *v) ? std::string(v) : d;
}
static int64_t now_s() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static std::string lan_address() {   // the device's IPv4 address on the local network, Wi-Fi first
  std::string best;
  struct ifaddrs* ifs = nullptr;
  if (getifaddrs(&ifs) != 0) return "";
  for (struct ifaddrs* i = ifs; i; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP))
      continue;
    char b[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &((struct sockaddr_in*)i->ifa_addr)->sin_addr, b, sizeof b);
    if (best.empty() || strncmp(i->ifa_name, "wlan", 4) == 0) best = b;
  }
  freeifaddrs(ifs);
  return best;
}

App::App() {
  server_ = env_or("MUSICCAT_SERVER", "https://musiccat.studio");
  while (!server_.empty() && server_.back() == '/') server_.pop_back();
  state_dir_ = env_or("MUSICCAT_MPC_STATE", state_dir_for(mpc::pluginFolder()));
  if (!getenv("MUSICCAT_MPC_STATE")) adopt_state(mpc::pluginFolder() + "/state", state_dir_);   // 0.1.0 kept it there
  base_port_ = port_ = atoi(env_or("MUSICCAT_MPC_PORT", "8095").c_str());
  signed_in_ = !Store(state_dir_).refresh_token().empty();
  status_ = signed_in_ ? "Signed in" : "Not signed in";
  if (signed_in_) jobs_ |= SYNC;   // sync on load
  worker_ = std::thread(&App::work, this);
}

App::~App() {
  stop_ = true;
  cv_.notify_all();
  // the worker is the only thread that starts server_thread_ (open_page), so join it first: joining the page first
  // races a page opened during close, and a still-joinable std::thread in ~App aborts the host (seen in host_sim)
  if (worker_.joinable()) worker_.join();
  if (server_thread_.joinable()) server_thread_.join();
}

void App::set_status(const std::string& s) {
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (status_ == s) return;
    status_ = s;
  }
  changed = true;
}

std::string App::status() const {
  std::lock_guard<std::mutex> lk(mu_);
  return status_;
}

std::string App::page_address() const { return host_ + ":" + std::to_string(port_); }

void App::sign_in_page() {
  if (serving_) {                                   // open already: show the address again
    { std::lock_guard<std::mutex> lk(mu_); page_until_ = now_s() + kPageIdleSeconds; }
    set_status("Open " + page_address());
    return;
  }
  open_page();
}

bool App::open_page() {
  if (server_thread_.joinable()) server_thread_.join();   // the page closed itself: open it again
  std::string why;
  if (!Http::available(&why)) { set_status(why); return false; }
  host_ = env_or("MUSICCAT_MPC_HOST", lan_address());
  if (host_.empty()) { set_status("No network"); return false; }
  int s = -1;
  for (int p = base_port_; p < base_port_ + kPorts && s < 0; p++) {
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) break;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)p);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr*)&a, sizeof a) == 0 && listen(s, 4) == 0) { port_ = p; break; }
    close(s);
    s = -1;
  }
  if (s < 0) { set_status("Can't open the page"); return false; }
  {
    std::lock_guard<std::mutex> lk(mu_);
    nonce_ = random_token(12);                      // the callback must carry it: a stranger's code is refused
    page_until_ = now_s() + kPageIdleSeconds;
  }
  listen_fd_ = s;
  serving_ = true;
  set_status("Open " + page_address());
  server_thread_ = std::thread(&App::serve, this);
  return true;
}

static void send_all(int fd, const std::string& r) {
  size_t off = 0;
  while (off < r.size()) {
    ssize_t n = send(fd, r.data() + off, r.size() - off, MSG_NOSIGNAL);
    if (n <= 0) break;
    off += (size_t)n;
  }
}

void App::serve() {
  const int s = listen_fd_;
  while (!stop_) {
    struct pollfd p = {s, POLLIN, 0};
    if (poll(&p, 1, 250) > 0) {
      int c = accept(s, nullptr, nullptr);
      if (c >= 0) {
        std::string req;
        char buf[2048];
        for (int i = 0; i < 20 && req.find("\r\n") == std::string::npos && req.size() < 8192; i++) {
          struct pollfd q = {c, POLLIN, 0};
          if (poll(&q, 1, 250) <= 0) continue;
          ssize_t n = recv(c, buf, sizeof buf, 0);
          if (n <= 0) break;
          req.append(buf, (size_t)n);
        }
        size_t eol = req.find("\r\n");
        if (eol != std::string::npos) send_all(c, handle_http(req.substr(0, eol)));
        close(c);
      }
    }
    std::lock_guard<std::mutex> lk(mu_);
    if (now_s() > page_until_) break;               // idle 15 minutes, or a minute after the sign-in
  }
  close(s);
  listen_fd_ = -1;
  serving_ = false;
}

// ---- the phone page --------------------------------------------------------------------------------------------
static std::string html_escape(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;";
    else if (c == '"') o += "&quot;"; else o += c;
  }
  return o;
}
// MusicCat's web look (theme.css: --nebula, glass card, .act-btn commit), so the phone page is plainly MusicCat
static std::string page(const std::string& body) {
  return std::string(
             "<!doctype html><html><head><meta charset=utf-8>"
             "<meta name=viewport content='width=device-width,initial-scale=1'><title>MusicCat Catalog Sync</title><style>"
             "body{font-family:'Segoe UI',system-ui,sans-serif;color:#e8e8f0;margin:0;min-height:100vh;display:flex;"
             "align-items:center;justify-content:center;text-align:center;background:"
             "radial-gradient(ellipse 70% 50% at 20% 10%,rgba(124,92,252,.18),transparent 60%),"
             "radial-gradient(ellipse 60% 50% at 80% 15%,rgba(252,92,125,.10),transparent 55%),"
             "radial-gradient(ellipse 80% 40% at 50% 100%,rgba(92,248,200,.07),transparent 65%),#0d0d0f}"
             "main{max-width:24rem;margin:1.5rem;padding:2rem 1.6rem;background:rgba(20,20,24,.72);"
             "border:1px solid rgba(255,255,255,.08);border-radius:16px;box-shadow:0 4px 24px rgba(0,0,0,.4)}"
             "img{height:96px}.eyebrow{font-size:11px;font-weight:700;letter-spacing:1px;color:#8888a8;margin:.4rem 0 0}"
             "h1{font-size:1.45rem;margin:.6rem 0}p{color:#b8b8c8;line-height:1.55;font-size:.97rem}"
             ".small{font-size:.85rem;color:#8888a8}a{color:#b9a7ff}"
             "a.btn{display:block;margin:1.3rem 0 .4rem;padding:.95rem 1.2rem;border-radius:8px;"
             "border:1px solid rgba(142,200,255,.55);background:rgba(142,200,255,.14);color:#8ec8ff;"
             "box-shadow:0 0 12px rgba(142,200,255,.45);text-decoration:none;font-size:1.05rem;font-weight:600}"
             "</style></head><body><main><img alt='' src='data:image/png;base64,") +
         kPageLogoPng + "'><div class=eyebrow>CATALOG SYNC FOR MPC</div>" + body + "</main></body></html>";
}
static std::string response(const std::string& status, const std::string& body) {
  return "HTTP/1.1 " + status + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " +
         std::to_string(body.size()) + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + body;
}
static std::string query_param(const std::string& query, const std::string& key) {
  size_t start = 0;
  while (start <= query.size()) {
    size_t end = query.find('&', start);
    if (end == std::string::npos) end = query.size();
    const std::string kv = query.substr(start, end - start);
    if (kv.compare(0, key.size() + 1, key + "=") == 0) {
      std::string v = kv.substr(key.size() + 1), o;   // URL-decode
      for (size_t i = 0; i < v.size(); i++) {
        if (v[i] == '%' && i + 2 < v.size()) { o += (char)strtol(v.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else o += v[i] == '+' ? ' ' : v[i];
      }
      return o;
    }
    start = end + 1;
  }
  return "";
}

std::string App::handle_http(const std::string& request_line) {
  // "GET /path?query HTTP/1.1"
  size_t sp1 = request_line.find(' '), sp2 = request_line.rfind(' ');
  if (sp1 == std::string::npos || sp2 <= sp1 || request_line.compare(0, sp1, "GET") != 0)
    return response("405 Method Not Allowed", page("<p>Not here.</p>"));
  const std::string target = request_line.substr(sp1 + 1, sp2 - sp1 - 1);
  const size_t q = target.find('?');
  const std::string path = target.substr(0, q), query = q == std::string::npos ? "" : target.substr(q + 1);
  std::string nonce, addr;
  {
    std::lock_guard<std::mutex> lk(mu_);
    nonce = nonce_;
    page_until_ = now_s() + kPageIdleSeconds;
    addr = page_address();
  }
  if (path == "/") {
    const std::string redirect = "http://" + addr + "/callback?s=" + nonce;
    const std::string login = server_ + "/auth/google/login?client=mpc&redirect=" + Http::urlencode(redirect);
    return response("200 OK",
                    page("<h1>Connect your MPC to MusicCat</h1>"
                         "<p>MusicCat keeps every project from this MPC with its mixdown, tempo and key in one "
                         "catalogue you can search and play from any browser.</p>"
                         "<a class=btn href=\"" + html_escape(login) + "\">Continue with Google</a>"
                         "<p class=small>New to MusicCat? This creates your free account. Already a member? "
                         "Use the Google account you signed up with.</p>"
                         "<p class=small>Keep this phone or computer on the same Wi-Fi as the MPC.</p>"));
  }
  if (path == "/callback") {
    const std::string code = query_param(query, "exchange_code");
    if (nonce.empty() || query_param(query, "s") != nonce || code.empty())
      return response("400 Bad Request", page("<h1>Not for this MPC</h1><p>This sign-in link isn't for this MPC. "
                                              "Tap Sign in on the MPC and open the address it shows.</p>"));
    {
      std::lock_guard<std::mutex> lk(mu_);
      code_ = code;
      jobs_ |= CODE;
      nonce_.clear();                                  // one use
      page_until_ = now_s() + 60;                      // done: the page closes in a minute
    }
    cv_.notify_all();
    return response("200 OK", page("<h1>You're connected</h1><p>Your MPC is syncing your projects now. You can close "
                                   "this page.</p><a class=btn href=\"" + html_escape(server_) +
                                   "/catalogue\">Open my catalogue</a>"));
  }
  return response("404 Not Found", page("<p>Not here.</p>"));
}

// ---- the worker ------------------------------------------------------------------------------------------------
void App::work() {
  HttpApi api(server_, &stop_);
  Store store(state_dir_);
  Syncer syncer(api, store, [this](const std::string& s) { set_status(s); });
  while (!stop_) {
    int jobs;
    std::string code;
    {
      std::unique_lock<std::mutex> lk(mu_);
      // the plugin's requests come as atomics from the audio thread (no notify there): look every 100 ms
      cv_.wait_for(lk, std::chrono::milliseconds(100), [&] { return stop_ || jobs_ != NONE || requests_.load(); });
      if (stop_) break;
      jobs = jobs_ | requests_.exchange(NONE);
      jobs_ = NONE;
      code.swap(code_);
    }
    if (jobs == NONE) continue;
    if (jobs & SIGN_OUT) {
      if (!signed_in_) { set_status("Not signed in"); continue; }
      if (now_s() > sign_out_armed_until_) {         // first tap: ask for a second
        sign_out_armed_until_ = now_s() + 6;
        set_status("Tap again to sign out");
        continue;
      }
      sign_out_armed_until_ = 0;
      syncer.sign_out();
      signed_in_ = false;
      set_status("Signed out");
      continue;
    }
    if (jobs & SIGN_IN) sign_in_page();
    if (jobs & CODE) {
      set_status("Signing in...");
      const std::string err = syncer.sign_in(code);
      if (!err.empty()) { set_status(err); continue; }
      signed_in_ = true;
      jobs |= SYNC;
    }
    if (!(jobs & SYNC)) continue;
    if (!syncer.signed_in()) { signed_in_ = false; set_status("Not signed in"); continue; }
    std::string why;
    if (!Http::available(&why)) { set_status(why); continue; }
    set_status("Looking for projects...");
    const std::vector<Project> projects = plan_projects(list_drive_files(drive_roots(), &stop_));
    if (stop_) break;
    const SyncReport rep = syncer.sync(projects, &stop_);
    if (rep.signed_out) { signed_in_ = false; set_status("Sign-in expired"); continue; }
    if (!rep.error.empty()) { set_status(rep.error); continue; }
    const int total = rep.uploaded + rep.unchanged;
    std::string s = rep.found == 0 ? "No projects found"
                    : "Synced " + std::to_string(total) + (total == 1 ? " project" : " projects");
    // "failed" will be tried again at the next sync; "skipped" the server refused for good (format, size) and is
    // left alone until the file changes. Short forms: the word "projects" makes these too long for the screen.
    if (rep.failed) s = "Synced " + std::to_string(total) + ", " + std::to_string(rep.failed) + " failed";
    else if (rep.rejected) s = "Synced " + std::to_string(total) + ", " + std::to_string(rep.rejected) + " skipped";
    set_status(s);
  }
}

}  // namespace mcs
