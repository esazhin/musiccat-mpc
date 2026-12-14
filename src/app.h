// SPDX-License-Identifier: MIT
/* app.h -- everything the plugin does off the audio thread: one worker thread (sign-in exchange, scans, uploads)
 * and, while signing in, a small web server for the phone. The plugin calls the request methods (cheap, never
 * blocking) and reads status(); `changed` is set whenever the status line changes, so process() can ask MPC to
 * redraw. Server and web-server thread loops follow mpc-vst-liminal-amp's tone3000.cpp (MIT).
 *
 * Environment overrides for tests: MUSICCAT_SERVER (default https://musiccat.studio), MUSICCAT_MPC_STATE (state
 * folder; default <plugin folder>/state), MUSICCAT_MPC_HOST (the address the phone uses), MUSICCAT_MPC_PORT
 * (first port tried, default 8095), MUSICCAT_MPC_ROOTS (see drives.h). */
#pragma once
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace mcs {

class App {
 public:
  App();
  ~App();
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  // safe from the audio thread (one atomic OR; the worker picks them up within 100 ms)
  void request_sign_in() { requests_.fetch_or(SIGN_IN); }    // open the phone page (again), show its address
  void request_sync() { requests_.fetch_or(SYNC); }          // scan + upload (when signed in)
  void request_sign_out() { requests_.fetch_or(SIGN_OUT); }  // first tap arms, a second within 6 s signs out
  std::string status() const;                                // not from the audio thread (takes a lock)
  bool signed_in() const { return signed_in_.load(); }
  // what the screen shows (the skin switches its buttons on it); safe from the audio thread
  enum Mode { SIGNED_OUT = 0, WAITING_FOR_PHONE = 1, SIGNED_IN = 2 };
  int mode() const { return signed_in_ ? SIGNED_IN : serving_ ? WAITING_FOR_PHONE : SIGNED_OUT; }
  std::atomic<bool> changed{false};

  // the web page's handling, exposed for tests: returns the HTTP response (status line, headers, body)
  std::string handle_http(const std::string& request_line);

 private:
  enum Job { NONE = 0, SYNC = 1, SIGN_OUT = 2, CODE = 4, SIGN_IN = 8 };
  void work();               // the worker thread
  void serve();              // the web server thread
  void sign_in_page();       // open the page (or show its address again)
  bool open_page();          // bind the port and start serve(); false: status says why
  void set_status(const std::string& s);
  std::string page_address() const;

  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::atomic<int> requests_{NONE};   // from the plugin (audio thread)
  int jobs_ = NONE;                   // from the web page and the constructor (under mu_)
  int64_t sign_out_armed_until_ = 0;  // worker only
  std::string code_;         // exchange code from the phone (CODE job)
  std::string status_;
  std::string server_, state_dir_, host_, nonce_;
  int base_port_ = 8095, port_ = 8095, listen_fd_ = -1;
  int64_t page_until_ = 0;   // the page closes itself after 15 idle minutes
  std::atomic<bool> stop_{false}, serving_{false}, signed_in_{false};
  std::thread worker_, server_thread_;
};

}  // namespace mcs
