// SPDX-License-Identifier: MIT
#include "syncer.h"
#include "util.h"
#include <sys/stat.h>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace mcs {

static const int kAnalysisVersion = 6;   // musiccat_shared.constants.ANALYSIS_VERSION (folder-import.js mirrors it too)

// ---- HttpApi ---------------------------------------------------------------------------------------------------
static std::vector<std::string> headers(const std::string& bearer) {
  std::vector<std::string> h = {"X-Requested-With: XMLHttpRequest", "Accept: application/json"};
  if (!bearer.empty()) h.push_back("Authorization: Bearer " + bearer);
  return h;
}

HttpResult HttpApi::exchange(const std::string& code) {
  const std::string body = "{\"exchange_code\":" + json_escape(code) + "}";
  return Http::request(server_ + "/auth/desktop-exchange", headers(""), &body, "application/json", cancel_);
}
HttpResult HttpApi::refresh(const std::string& refresh_token) {
  const std::string body;
  return Http::request(server_ + "/auth/refresh", headers(refresh_token), &body, "", cancel_);
}
HttpResult HttpApi::sync_project(const std::string& access, const std::string& json) {
  return Http::request(server_ + "/api/v1/sync", headers(access), &json, "application/json", cancel_, 60);
}
HttpResult HttpApi::upload(const std::string& access, const std::string& project_id, const std::string& path) {
  return Http::upload(server_ + "/api/v1/projects/" + project_id + "/upload", headers(access), "file", path, cancel_);
}

// ---- Store -----------------------------------------------------------------------------------------------------
static bool write_atomic(const std::string& path, const std::string& text) {
  const std::string tmp = path + ".tmp";
  FILE* f = fopen(tmp.c_str(), "wb");
  if (!f) return false;
  chmod(tmp.c_str(), 0600);
  bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
  ok = (fflush(f) == 0) && ok;
  ok = (fclose(f) == 0) && ok;
  if (ok && rename(tmp.c_str(), path.c_str()) == 0) return true;
  remove(tmp.c_str());
  return false;
}
static std::string read_all(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string Store::refresh_token() const {
  std::string t = read_all(dir_ + "/auth");
  while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ')) t.pop_back();
  return t;
}
bool Store::save_refresh_token(const std::string& t) const {
  mkdir(dir_.c_str(), 0700);
  return write_atomic(dir_ + "/auth", t + "\n");
}
void Store::clear_refresh_token() const { remove((dir_ + "/auth").c_str()); }

// one line per file: "ok|rej <TAB> size <TAB> mtime <TAB> path"
std::map<std::string, SyncedRec> Store::load_synced() const {
  std::map<std::string, SyncedRec> m;
  std::istringstream in(read_all(dir_ + "/synced"));
  std::string line;
  while (std::getline(in, line)) {
    size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
    size_t c = b == std::string::npos ? b : line.find('\t', b + 1);
    if (c == std::string::npos) continue;
    SyncedRec r;
    r.rejected = line.compare(0, a, "rej") == 0;
    r.size = strtoull(line.substr(a + 1, b - a - 1).c_str(), nullptr, 10);
    r.mtime = strtoll(line.substr(b + 1, c - b - 1).c_str(), nullptr, 10);
    m[line.substr(c + 1)] = r;
  }
  return m;
}
bool Store::save_synced(const std::map<std::string, SyncedRec>& m) const {
  std::string text;
  for (auto& kv : m)
    text += std::string(kv.second.rejected ? "rej" : "ok") + "\t" + std::to_string(kv.second.size) + "\t" +
            std::to_string(kv.second.mtime) + "\t" + kv.first + "\n";
  mkdir(dir_.c_str(), 0700);
  return write_atomic(dir_ + "/synced", text);
}

// ---- Syncer ----------------------------------------------------------------------------------------------------
std::string Syncer::payload_json(const Project& p) {
  const std::string name = json_escape(p.name);
  return "{\"projects\":[{\"project_id\":" + json_escape(p.id) + ",\"name\":" + name + ",\"raw_name\":" + name +
         ",\"kind\":\"daw\",\"daw_type\":\"mpc\",\"fingerprint\":{\"path_hash\":\"mpc-plugin\",\"file_size_bytes\":" +
         std::to_string(p.xpj.size) + ",\"modified_at\":" + std::to_string(p.xpj.mtime) +
         ",\"analysis_version\":" + std::to_string(kAnalysisVersion) + "},\"project_file_modified_at\":" +
         std::to_string(p.xpj.mtime) + "}]}";
}

static std::string short_reason(const HttpResult& r) {
  if (!r.error.empty()) return r.error == "Needs libcurl" || r.error == "libcurl too old" ? r.error : "No connection";
  return "Server error " + std::to_string(r.status);
}

std::string Syncer::sign_in(const std::string& exchange_code) {
  HttpResult r = api_.exchange(exchange_code);
  if (r.status == 404 || r.status == 410) return "Sign-in code expired";
  if (r.status != 200) return short_reason(r);
  const std::string access = json_field(r.body, "access_token"), refresh = json_field(r.body, "refresh_token");
  if (access.empty() || refresh.empty()) return "Unexpected answer";
  if (!store_.save_refresh_token(refresh)) return "Can't save sign-in";
  access_ = access;
  signed_out_ = false;
  return "";
}

void Syncer::sign_out() {
  store_.clear_refresh_token();
  access_.clear();
}

bool Syncer::refresh() {
  const std::string rt = store_.refresh_token();
  if (rt.empty()) { signed_out_ = true; return false; }
  HttpResult r = api_.refresh(rt);
  if (r.status == 401) {                       // revoked or expired: the member has to sign in again
    store_.clear_refresh_token();
    access_.clear();
    signed_out_ = true;
    return false;
  }
  if (r.status != 200) { last_error_ = short_reason(r); return false; }
  const std::string access = json_field(r.body, "access_token"), next = json_field(r.body, "refresh_token");
  if (access.empty() || next.empty()) { last_error_ = "Unexpected answer"; return false; }
  // the old refresh token is spent now: keep the new one before anything else can fail
  if (!store_.save_refresh_token(next)) { last_error_ = "Can't save sign-in"; return false; }
  access_ = access;
  return true;
}

HttpResult Syncer::call(const std::function<HttpResult(const std::string&)>& fn) {
  if (access_.empty() && !refresh()) { HttpResult r; r.status = signed_out_ ? 401 : 0; r.error = last_error_; return r; }
  HttpResult r = fn(access_);
  if (r.status == 401 && refresh()) r = fn(access_);
  return r;
}

std::string state_dir_for(const std::string& plugin_folder) {
  const size_t a = plugin_folder.rfind('/');
  if (a == std::string::npos || a == 0) return plugin_folder.empty() ? "state" : plugin_folder + "/state";
  const std::string plugins = plugin_folder.substr(0, a);          // .../VST2 Plugins
  const size_t b = plugins.rfind('/');
  if (b == std::string::npos) return plugin_folder + "/state";
  return plugins.substr(0, b) + "/.musiccat-catalog-sync";          // the drive (b == 0: the root)
}

bool adopt_state(const std::string& from, const std::string& to) {
  const Store old_store(from), new_store(to);
  if (from == to || !new_store.refresh_token().empty()) return false;
  const std::string token = old_store.refresh_token();
  if (token.empty()) return false;
  if (!new_store.save_synced(old_store.load_synced()) || !new_store.save_refresh_token(token)) return false;
  return true;
}

SyncReport Syncer::sync(const std::vector<Project>& projects, const std::atomic<bool>* cancel) {
  SyncReport rep;
  rep.found = (int)projects.size();
  signed_out_ = false;
  last_error_.clear();
  std::map<std::string, SyncedRec> done = store_.load_synced();
  auto same = [&](const FileEntry& f) {
    auto it = done.find(f.path);
    return it != done.end() && it->second.size == f.size && it->second.mtime == f.mtime;
  };
  auto record = [&](const FileEntry& f, bool rejected) { done[f.path] = SyncedRec{f.size, f.mtime, rejected}; };

  std::vector<const Project*> todo;
  for (const Project& p : projects) {
    if (same(p.xpj) && (!p.has_mixdown || same(p.mixdown))) {
      bool rej = done[p.xpj.path].rejected || (p.has_mixdown && done[p.mixdown.path].rejected);
      rej ? rep.rejected++ : rep.unchanged++;
    } else {
      todo.push_back(&p);
    }
  }

  int n = 0;
  for (const Project* p : todo) {
    if (cancel && cancel->load()) break;
    status_("Syncing " + std::to_string(++n) + " of " + std::to_string((int)todo.size()));
    const std::string json = payload_json(*p);
    HttpResult r = call([&](const std::string& a) { return api_.sync_project(a, json); });
    if (signed_out_) { rep.signed_out = true; break; }
    if (r.status == 0) { rep.error = r.error.empty() ? "No connection" : r.error; break; }
    if (r.status < 200 || r.status >= 300) { rep.failed++; continue; }

    bool ok = true, rejected = false;
    for (int k = 0; k < 2; k++) {
      const bool is_mix = k == 1;
      if (is_mix && !p->has_mixdown) continue;
      const FileEntry& f = is_mix ? p->mixdown : p->xpj;
      if (same(f) && !done[f.path].rejected) continue;   // this file is already up; only the other changed
      HttpResult u = call([&](const std::string& a) { return api_.upload(a, p->id, f.path); });
      if (signed_out_) { rep.signed_out = true; break; }
      if (u.status >= 200 && u.status < 300) { record(f, false); continue; }
      if (u.status == 0) { rep.error = u.error.empty() ? "No connection" : u.error; ok = false; break; }
      if (u.status >= 400 && u.status < 500 && u.status != 401 && u.status != 403 && u.status != 404 && u.status != 429) {
        record(f, true);                                  // too large, wrong format...: park until the file changes
        rejected = true;
      } else {
        ok = false;                                       // 5xx, 429...: try again at the next sync
      }
    }
    store_.save_synced(done);
    if (rep.signed_out || !rep.error.empty()) break;
    if (!ok) rep.failed++;
    else if (rejected) rep.rejected++;
    else rep.uploaded++;
  }
  return rep;
}

}  // namespace mcs
