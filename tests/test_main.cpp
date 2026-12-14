// SPDX-License-Identifier: MIT
// Hermetic tests: planner, JSON helpers, and one sync pass against a fake API (no network, no device, no server).
// Build + run: sh tests/run.sh
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <unistd.h>
#include <vector>
#include "../src/planner.h"
#include "../src/syncer.h"
#include "../src/util.h"

using namespace mcs;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond)                                                                 \
  do {                                                                              \
    if (cond) g_pass++;                                                             \
    else { g_fail++; fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)
#define EQ(a, b) CHECK((a) == (b))

static FileEntry F(const std::string& p, int64_t mtime = 100, uint64_t size = 10) { return {p, size, mtime}; }

static const Project* find(const std::vector<Project>& ps, const std::string& name) {
  for (const Project& p : ps) if (p.name == name) return &p;
  return nullptr;
}

// ---- planner ---------------------------------------------------------------------------------------------------
static void test_planner() {
  std::vector<FileEntry> files = {
    F("/media/SD/Beats/Song.xpj", 100),
    F("/media/SD/Beats/Song_[ProjectData]/Project Preview.wav", 120),
    F("/media/SD/Beats/Song_[ProjectData]/Kick.wav", 130),          // a sample, never a mixdown
    F("/media/SD/Beats/Song.wav", 140),                             // the preview still wins
    F("/media/SD/Jams/Jam 1.xpj", 200),
    F("/media/SD/Jams/Jam 1 final.wav", 210),                       // prefixed
    F("/media/SD/Jams/Other.wav", 220),
    F("/media/SD/Solo/Idea.xpj", 300),
    F("/media/SD/Solo/bounce/whatever.wav", 310),                   // only project in folder: newest audio
    F("/media/SD/Two/A.xpj", 400),
    F("/media/SD/Two/B.xpj", 400),
    F("/media/SD/Two/unrelated.wav", 410),                          // two projects: no guess
    F("/media/SD/Backups/Old.xpj", 500),                            // backup folder skipped
    F("/media/SD/.Trash/Gone.xpj", 500),                            // hidden skipped
    F("/media/SD/Beats/Song_[ProjectData]/Nested.xpj", 500),        // inside a data folder: not a project
    F("/media/SD/Expansions/Rawcutz/RAWCUTZ Demo Project.xpj", 500), // an expansion's demo song: not the member's
  };
  std::vector<Project> ps = plan_projects(files);
  EQ(ps.size(), (size_t)5);   // Song, Jam 1, Idea, A, B
  const Project* song = find(ps, "Song");
  CHECK(song && song->has_mixdown && song->mixdown.path == "/media/SD/Beats/Song_[ProjectData]/Project Preview.wav");
  const Project* jam = find(ps, "Jam 1");
  CHECK(jam && jam->has_mixdown && jam->mixdown.path == "/media/SD/Jams/Jam 1 final.wav");
  const Project* idea = find(ps, "Idea");
  CHECK(idea && idea->has_mixdown && idea->mixdown.path == "/media/SD/Solo/bounce/whatever.wav");
  const Project* a = find(ps, "A");
  CHECK(a && !a->has_mixdown);
  CHECK(!find(ps, "Old") && !find(ps, "Gone") && !find(ps, "Nested") && !find(ps, "RAWCUTZ Demo Project"));
  CHECK(is_skipped_dir("Expansions") && is_skipped_dir("EXPANSIONS") && !is_skipped_dir("Expansion ideas"));
  // newest first
  EQ(ps.front().name, std::string("A"));   // A and B are newest (same time): the path breaks the tie
  EQ(ps.back().name, std::string("Song"));
  // ids: 12 hex, stable, path-specific
  EQ(song->id.size(), (size_t)12);
  EQ(song->id, project_id("/media/SD/Beats/Song.xpj"));
  CHECK(project_id("/media/SD/Beats/Song.xpj") != project_id("/media/USB/Beats/Song.xpj"));
  // case-insensitive preview folder match
  std::vector<Project> ps2 = plan_projects({F("/m/x/Track.xpj"), F("/m/x/TRACK_[PROJECTDATA]/project preview.WAV")});
  CHECK(ps2.size() == 1 && ps2[0].has_mixdown);
}

// ---- util ------------------------------------------------------------------------------------------------------
static void test_util() {
  EQ(hex(sha256("abc")), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  EQ(json_escape("a\"b\\c\n"), std::string("\"a\\\"b\\\\c\\n\""));
  const std::string j = "{\"access_token\": \"AT\", \"refresh_token\":\"R\\\"T\", \"user\": {\"email\": \"e@x\"}, \"n\": 42}";
  EQ(json_field(j, "access_token"), std::string("AT"));
  EQ(json_field(j, "refresh_token"), std::string("R\"T"));
  EQ(json_field(j, "email"), std::string("e@x"));
  EQ(json_field(j, "n"), std::string("42"));
  EQ(json_field(j, "missing"), std::string(""));
}

// ---- syncer against a fake API ---------------------------------------------------------------------------------
struct FakeApi : Api {
  std::string valid_access = "A1", valid_refresh = "R1";
  int next = 2;
  bool refresh_revoked = false, offline = false;
  std::map<std::string, long> upload_status;        // path -> status to answer (default 200)
  std::vector<std::string> calls;
  HttpResult ok(const std::string& body = "{}") { HttpResult r; r.status = 200; r.body = body; return r; }
  HttpResult st(long s) { HttpResult r; r.status = s; return r; }
  HttpResult net() { HttpResult r; r.error = "Couldn't connect"; return r; }
  HttpResult exchange(const std::string& code) override {
    calls.push_back("exchange " + code);
    if (code != "GOOD") return st(404);
    return ok("{\"access_token\":\"" + valid_access + "\",\"refresh_token\":\"" + valid_refresh + "\"}");
  }
  HttpResult refresh(const std::string& rt) override {
    calls.push_back("refresh " + rt);
    if (offline) return net();
    if (refresh_revoked || rt != valid_refresh) return st(401);
    valid_access = "A" + std::to_string(next);
    valid_refresh = "R" + std::to_string(next++);   // rotation
    return ok("{\"access_token\":\"" + valid_access + "\",\"refresh_token\":\"" + valid_refresh + "\"}");
  }
  HttpResult sync_project(const std::string& access, const std::string& json) override {
    calls.push_back("sync " + json_field(json, "project_id"));
    if (offline) return net();
    return access == valid_access ? ok() : st(401);
  }
  HttpResult upload(const std::string& access, const std::string& /*id*/, const std::string& path) override {
    calls.push_back("upload " + path);
    if (offline) return net();
    if (access != valid_access) return st(401);
    auto it = upload_status.find(path);
    return st(it == upload_status.end() ? 200 : it->second);
  }
  int count(const std::string& prefix) const {
    int n = 0;
    for (auto& c : calls) if (c.compare(0, prefix.size(), prefix) == 0) n++;
    return n;
  }
};

static std::string temp_dir() {
  char tmpl[] = "/tmp/mcs-test-XXXXXX";
  return mkdtemp(tmpl);
}

static void test_syncer() {
  const std::string dir = temp_dir();
  Store store(dir);
  FakeApi api;
  std::vector<std::string> statuses;
  Syncer s(api, store, [&](const std::string& t) { statuses.push_back(t); });
  std::vector<Project> ps = plan_projects({F("/m/a/One.xpj", 10), F("/m/a/One_[ProjectData]/Project Preview.wav", 11),
                                           F("/m/b/Two.xpj", 20)});

  CHECK(!s.signed_in());
  EQ(s.sign_in("BAD"), std::string("Sign-in code expired"));
  EQ(s.sign_in("GOOD"), std::string(""));
  CHECK(s.signed_in());
  EQ(store.refresh_token(), std::string("R1"));

  // first pass: everything goes up
  SyncReport r = s.sync(ps, nullptr);
  EQ(r.found, 2); EQ(r.uploaded, 2); EQ(r.failed, 0);
  EQ(api.count("sync "), 2); EQ(api.count("upload "), 3);
  CHECK(!statuses.empty() && statuses.back() == "Syncing 2 of 2");

  // second pass: nothing new
  api.calls.clear();
  r = s.sync(ps, nullptr);
  EQ(r.unchanged, 2); EQ(r.uploaded, 0); EQ(api.count("upload "), 0); EQ(api.count("sync "), 0);

  // the .xpj changed: only it goes up again
  api.calls.clear();
  ps = plan_projects({F("/m/a/One.xpj", 30), F("/m/a/One_[ProjectData]/Project Preview.wav", 11), F("/m/b/Two.xpj", 20)});
  r = s.sync(ps, nullptr);
  EQ(r.uploaded, 1); EQ(api.count("upload /m/a/One.xpj"), 1); EQ(api.count("upload /m/a/One_"), 0);

  // the access token expired: one refresh (rotating the stored token), then the call succeeds
  api.calls.clear();
  api.valid_access = "EXPIRED-ELSEWHERE";
  ps = plan_projects({F("/m/a/One.xpj", 40)});
  r = s.sync(ps, nullptr);
  EQ(r.uploaded, 1); EQ(api.count("refresh "), 1); EQ(store.refresh_token(), api.valid_refresh);

  // the server rejects a file (413): parked, not retried until it changes; a 500 is retried next time
  api.calls.clear();
  ps = plan_projects({F("/m/c/Big.xpj", 50), F("/m/d/Flaky.xpj", 60)});
  api.upload_status["/m/c/Big.xpj"] = 413;
  api.upload_status["/m/d/Flaky.xpj"] = 500;
  r = s.sync(ps, nullptr);
  EQ(r.rejected, 1); EQ(r.failed, 1);
  api.calls.clear();
  r = s.sync(ps, nullptr);
  EQ(api.count("upload /m/c/Big.xpj"), 0); EQ(api.count("upload /m/d/Flaky.xpj"), 1); EQ(r.rejected, 1);

  // offline: the pass stops with a reason and records nothing
  api.calls.clear();
  api.offline = true;
  api.upload_status.clear();
  ps = plan_projects({F("/m/e/New.xpj", 70)});
  r = s.sync(ps, nullptr);
  CHECK(!r.error.empty()); EQ(r.uploaded, 0);
  api.offline = false;

  // sign-in revoked on the server: signed out, token gone
  api.calls.clear();
  api.valid_access = "EXPIRED-AGAIN";
  api.refresh_revoked = true;
  r = s.sync(ps, nullptr);
  CHECK(r.signed_out); CHECK(!s.signed_in()); EQ(store.refresh_token(), std::string(""));

  // the payload matches ProjectSyncPayload as the browser import sends it
  const std::string j = Syncer::payload_json(ps[0]);
  EQ(json_field(j, "daw_type"), std::string("mpc"));
  EQ(json_field(j, "kind"), std::string("daw"));
  EQ(json_field(j, "path_hash"), std::string("mpc-plugin"));
  EQ(json_field(j, "modified_at"), std::string("70"));
  EQ(json_field(j, "analysis_version"), std::string("6"));
}

static void test_state_location() {
  EQ(state_dir_for("/nvme/VST2 Plugins/MusicCat - VST - Catalog Sync"), std::string("/nvme/.musiccat-catalog-sync"));
  EQ(state_dir_for("/media/MPC card/VST2 Plugins/X"), std::string("/media/MPC card/.musiccat-catalog-sync"));
  EQ(state_dir_for(""), std::string("state"));
  CHECK(is_skipped_dir(".musiccat-catalog-sync"));   // never scanned as projects

  // an update keeps the member signed in and the record of what is already up
  const std::string root = temp_dir(), from = root + "/old", to = root + "/new";
  CHECK(!adopt_state(from, to));                            // nothing to adopt
  Store old_store(from);
  CHECK(old_store.save_refresh_token("tok-1"));
  CHECK(old_store.save_synced({{"/m/a.xpj", SyncedRec{10, 20, false}}}));
  CHECK(adopt_state(from, to));
  Store new_store(to);
  EQ(new_store.refresh_token(), std::string("tok-1"));
  EQ(new_store.load_synced().size(), (size_t)1);
  CHECK(old_store.save_refresh_token("tok-old"));
  CHECK(!adopt_state(from, to));                            // never overwrites a sign-in already there
  EQ(new_store.refresh_token(), std::string("tok-1"));
}

int main() {
  test_planner();
  test_state_location();
  test_util();
  test_syncer();
  printf("%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
