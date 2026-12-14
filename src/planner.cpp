// SPDX-License-Identifier: MIT
#include "planner.h"
#include "util.h"
#include <algorithm>
#include <map>
#include <set>

namespace mcs {

// Mirrors musiccat_shared.constants (AUDIO_EXTENSIONS, MIXDOWN_FOLDER_NAMES) and the scanner's skip lists, as
// folder-import.js does. A new audio format must be added there and here.
static const std::set<std::string> kAudio = {".wav", ".mp3", ".flac", ".aiff", ".aif", ".ogg", ".m4a", ".wma"};
static const std::set<std::string> kMixdownDirs = {"mixdown", "mixdowns", "mix", "export", "exports", "bounce",
                                                   "bounces", "render", "renders", "master", "masters",
                                                   "audio bounce"};
static const std::set<std::string> kSkipDirs = {"__pycache__", "node_modules", "auto-backups", "auto saves",
                                                "auto save", "backup", "backups", "versions", "edits", "freeze",
                                                "images", "trash",
                                                // MPC: installed expansion packs (Akai / third-party demo songs), not
                                                // the member's work
                                                "expansions"};

static std::string ext_of(const std::string& name) {
  size_t i = name.rfind('.');
  return (i != std::string::npos && i > 0) ? lower(name.substr(i)) : "";
}
static std::string stem_of(const std::string& name) {
  size_t i = name.rfind('.');
  return (i != std::string::npos && i > 0) ? name.substr(0, i) : name;
}
static std::string dir_of(const std::string& path) {
  size_t i = path.rfind('/');
  return i == std::string::npos ? "" : path.substr(0, i);
}
static std::string base_of(const std::string& path) {
  size_t i = path.rfind('/');
  return i == std::string::npos ? path : path.substr(i + 1);
}

bool is_audio_name(const std::string& name) { return kAudio.count(ext_of(name)) > 0; }
bool is_skipped_dir(const std::string& name) { return name.empty() || name[0] == '.' || kSkipDirs.count(lower(name)); }
bool is_data_dir(const std::string& name) {
  const std::string l = lower(name);
  return l.find("[projectdata]") != std::string::npos || l.find("[keygroups]") != std::string::npos;
}

std::string project_id(const std::string& xpj_path) { return hex(sha256("mpc-plugin\n" + xpj_path)).substr(0, 12); }

static const FileEntry* newest(const std::vector<const FileEntry*>& list) {
  const FileEntry* best = nullptr;
  for (const FileEntry* f : list)
    if (!best || f->mtime > best->mtime) best = f;
  return best;
}

std::vector<Project> plan_projects(const std::vector<FileEntry>& files) {
  std::vector<const FileEntry*> xpjs;
  std::map<std::string, std::vector<const FileEntry*>> audio_by_dir;   // directory (lower case) -> audio files
  std::map<std::string, const FileEntry*> previews;                    // data directory (lower case) -> preview
  for (const FileEntry& f : files) {
    const std::string name = base_of(f.path), dir = dir_of(f.path);
    if (name.empty() || name[0] == '.') continue;
    // any skipped or data folder on the way down?
    bool skip = false, in_data = false;
    size_t start = 1;
    while (start < dir.size()) {
      size_t end = dir.find('/', start);
      if (end == std::string::npos) end = dir.size();
      const std::string seg = dir.substr(start, end - start);
      if (is_data_dir(seg)) {
        in_data = true;
        if (end != dir.size()) skip = true;   // deeper than the data folder itself
        break;
      }
      if (is_skipped_dir(seg)) { skip = true; break; }
      start = end + 1;
    }
    if (skip) continue;
    if (in_data) {
      if (lower(stem_of(name)) == "project preview" && is_audio_name(name)) previews[lower(dir)] = &f;
      continue;
    }
    if (ext_of(name) == ".xpj") xpjs.push_back(&f);
    else if (is_audio_name(name)) audio_by_dir[lower(dir)].push_back(&f);
  }

  std::map<std::string, int> xpjs_per_dir;
  for (const FileEntry* x : xpjs) xpjs_per_dir[lower(dir_of(x->path))]++;

  std::vector<Project> out;
  for (const FileEntry* x : xpjs) {
    Project p;
    p.xpj = *x;
    p.name = stem_of(base_of(x->path));
    p.id = project_id(x->path);
    const std::string dir = lower(dir_of(x->path)), stem = lower(p.name);
    const FileEntry* mix = nullptr;
    auto pv = previews.find(dir + "/" + stem + "_[projectdata]");
    if (pv != previews.end()) mix = pv->second;
    if (!mix) {
      std::vector<const FileEntry*> pool = audio_by_dir[dir];
      for (auto& kv : audio_by_dir) {   // mixdown-named subfolders, one level down
        if (kv.first.size() <= dir.size() + 1 || kv.first.compare(0, dir.size() + 1, dir + "/") != 0) continue;
        const std::string rest = kv.first.substr(dir.size() + 1);
        if (rest.find('/') == std::string::npos && kMixdownDirs.count(rest))
          pool.insert(pool.end(), kv.second.begin(), kv.second.end());
      }
      std::vector<const FileEntry*> exact, prefixed;
      for (const FileEntry* a : pool) {
        const std::string s = lower(stem_of(base_of(a->path)));
        if (s == stem) exact.push_back(a);
        if (s.compare(0, stem.size(), stem) == 0) prefixed.push_back(a);
      }
      mix = newest(exact);
      if (!mix) mix = newest(prefixed);
      if (!mix && xpjs_per_dir[dir] == 1) mix = newest(pool);
    }
    if (mix) { p.has_mixdown = true; p.mixdown = *mix; }
    out.push_back(std::move(p));
  }
  std::sort(out.begin(), out.end(), [](const Project& a, const Project& b) {
    return a.newest() != b.newest() ? a.newest() > b.newest() : a.xpj.path < b.xpj.path;
  });
  return out;
}

}  // namespace mcs
