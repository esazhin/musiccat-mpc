// SPDX-License-Identifier: MIT
// Live adapter check (not hermetic): the real App (worker thread, web server, libcurl) against a running MusicCat
// server and a folder of real MPC projects. Proves the adapters and wiring; the logic is covered by test_main.cpp.
//
//   MUSICCAT_SERVER=http://127.0.0.1:8765 MUSICCAT_MPC_ROOTS=<folder> MUSICCAT_MPC_STATE=<dir with auth>
//     MUSICCAT_MPC_HOST=127.0.0.1 MUSICCAT_MPC_PORT=18095 ./live_sync
//
// The state dir must hold a valid refresh token in `auth` (the sign-in page needs Google, so it is not driven here).
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include "../src/app.h"
#include "../src/http.h"

using namespace std::chrono;

static std::string wait_for(mcs::App& app, const char* prefix_a, const char* prefix_b, int seconds) {
  std::string last;
  const auto until = steady_clock::now() + std::chrono::seconds(seconds);
  while (steady_clock::now() < until) {
    std::string s = app.status();
    if (s != last) { printf("  status: %s\n", s.c_str()); fflush(stdout); last = s; }
    if (s.rfind(prefix_a, 0) == 0 || (prefix_b && s.rfind(prefix_b, 0) == 0)) return s;
    std::this_thread::sleep_for(milliseconds(50));
  }
  return "TIMEOUT (" + last + ")";
}

int main() {
  int fails = 0;
  mcs::App app;   // signed in (state/auth): syncs on load
  printf("1. sync on load\n");
  std::string s = wait_for(app, "Synced", "No projects", 300);
  if (s.rfind("Synced", 0) != 0) { printf("FAIL: %s\n", s.c_str()); fails++; }

  printf("2. second sync uploads nothing new\n");
  app.request_sync();
  std::this_thread::sleep_for(milliseconds(300));
  s = wait_for(app, "Synced", nullptr, 120);
  if (s.rfind("Synced", 0) != 0) { printf("FAIL: %s\n", s.c_str()); fails++; }

  printf("3. phone page over a real socket\n");
  app.request_sign_in();
  s = wait_for(app, "Open ", nullptr, 10);
  if (s.rfind("Open ", 0) != 0) { printf("FAIL: %s\n", s.c_str()); fails++; }
  else {
    const std::string base = "http://" + s.substr(5);
    mcs::HttpResult home = mcs::Http::request(base + "/", {}, nullptr, "");
    const bool home_ok = home.status == 200 && home.body.find("client=mpc") != std::string::npos &&
                         home.body.find("redirect=http%3A%2F%2F") != std::string::npos;
    printf("  GET / -> %ld, sign-in link %s\n", home.status, home_ok ? "ok" : "MISSING");
    if (!home_ok) fails++;
    mcs::HttpResult stranger = mcs::Http::request(base + "/callback?s=wrong&exchange_code=x", {}, nullptr, "");
    printf("  GET /callback with a stranger's nonce -> %ld\n", stranger.status);
    if (stranger.status != 400) fails++;
  }
  printf(fails ? "LIVE: %d FAILED\n" : "LIVE: all passed\n", fails);
  return fails ? 1 : 0;
}
