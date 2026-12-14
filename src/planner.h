// SPDX-License-Identifier: MIT
/* planner.h -- which MPC projects are on the drives, and each one's mixdown (pure logic: names, sizes, dates).
 *
 * The MPC subset of MusicCat's browser import (server static/js/folder-import.js planFolderImport) and of the
 * desktop scanner's rules: a project is a `.xpj`; its mixdown is `<stem>_[ProjectData]/Project Preview.<audio>`,
 * else the newest audio file in the same folder (or a mixdown-named subfolder of it) named exactly like the
 * project, else one whose name starts with the project's name, else the only audio file when the folder holds a
 * single project. Hidden, backup and other `[ProjectData]` contents are ignored. */
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace mcs {

struct FileEntry {
  std::string path;     // absolute, '/' separated
  uint64_t size = 0;
  int64_t mtime = 0;    // seconds since the epoch
};

struct Project {
  std::string id;       // 12 hex characters, stable for the same .xpj path
  std::string name;     // the .xpj's stem
  FileEntry xpj;
  bool has_mixdown = false;
  FileEntry mixdown;
  int64_t newest() const { return has_mixdown && mixdown.mtime > xpj.mtime ? mixdown.mtime : xpj.mtime; }
};

bool is_audio_name(const std::string& name);
bool is_skipped_dir(const std::string& name);   // hidden, backups, trash...
bool is_data_dir(const std::string& name);      // "<stem>_[ProjectData]" or "[Keygroups]" folders
std::string project_id(const std::string& xpj_path);

// projects found in `files`, newest first
std::vector<Project> plan_projects(const std::vector<FileEntry>& files);

}  // namespace mcs
