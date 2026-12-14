// SPDX-License-Identifier: MIT
/* syncer.h -- sign-in state and one sync pass against the MusicCat API (worker thread only).
 *
 * Api is the boundary: HttpApi talks to the real server through libcurl; tests pass a fake. Store keeps the two
 * files in the plugin's state folder: the refresh token (rotated on every refresh, written atomically) and what
 * has been uploaded (path, size, mtime, ok or rejected). */
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "http.h"
#include "planner.h"

namespace mcs {

class Api {
 public:
  virtual ~Api() = default;
  virtual HttpResult exchange(const std::string& code) = 0;                   // POST /auth/desktop-exchange
  virtual HttpResult refresh(const std::string& refresh_token) = 0;           // POST /auth/refresh
  virtual HttpResult sync_project(const std::string& access, const std::string& json) = 0;   // POST /api/v1/sync
  virtual HttpResult upload(const std::string& access, const std::string& project_id, const std::string& path) = 0;
};

class HttpApi : public Api {
 public:
  HttpApi(std::string server, const std::atomic<bool>* cancel) : server_(std::move(server)), cancel_(cancel) {}
  HttpResult exchange(const std::string& code) override;
  HttpResult refresh(const std::string& refresh_token) override;
  HttpResult sync_project(const std::string& access, const std::string& json) override;
  HttpResult upload(const std::string& access, const std::string& project_id, const std::string& path) override;
  const std::string& server() const { return server_; }

 private:
  std::string server_;
  const std::atomic<bool>* cancel_;
};

struct SyncedRec {
  uint64_t size = 0;
  int64_t mtime = 0;
  bool rejected = false;   // the server refused this exact file (4xx): not retried until it changes
};

class Store {
 public:
  explicit Store(std::string dir) : dir_(std::move(dir)) {}
  std::string refresh_token() const;
  bool save_refresh_token(const std::string& t) const;   // atomic (temp + rename), mode 600
  void clear_refresh_token() const;
  std::map<std::string, SyncedRec> load_synced() const;
  bool save_synced(const std::map<std::string, SyncedRec>& m) const;

 private:
  std::string dir_;
};

// Where the sign-in and the sync record live: a hidden folder on the drive that holds "VST2 Plugins", outside the
// plugin's own folder, because installing an update replaces that folder (and would sign the member out and send
// everything again). "/nvme/VST2 Plugins/MusicCat - VST - Catalog Sync" -> "/nvme/.musiccat-catalog-sync". The scan
// skips hidden folders, so it is never mistaken for projects.
std::string state_dir_for(const std::string& plugin_folder);
// Move an older install's sign-in and sync record to `to`, when `to` has no sign-in yet. True if it did.
bool adopt_state(const std::string& from, const std::string& to);

struct SyncReport {
  int found = 0, uploaded = 0, unchanged = 0, failed = 0, rejected = 0;
  bool signed_out = false;     // the server no longer accepts the sign-in
  std::string error;           // a transport error that stopped the pass (no network...)
};

class Syncer {
 public:
  using StatusFn = std::function<void(const std::string&)>;
  Syncer(Api& api, const Store& store, StatusFn status) : api_(api), store_(store), status_(std::move(status)) {}

  bool signed_in() const { return !store_.refresh_token().empty(); }
  std::string sign_in(const std::string& exchange_code);   // "" on success, else a short reason
  void sign_out();
  SyncReport sync(const std::vector<Project>& projects, const std::atomic<bool>* cancel);

  static std::string payload_json(const Project& p);        // the /api/v1/sync body for one project

 private:
  bool refresh();                                           // false: signed out or offline (see last_error_)
  HttpResult call(const std::function<HttpResult(const std::string&)>& fn);   // retries once after a refresh
  Api& api_;
  const Store& store_;
  StatusFn status_;
  std::string access_;
  bool signed_out_ = false;
  std::string last_error_;
};

}  // namespace mcs
