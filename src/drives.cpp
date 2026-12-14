// SPDX-License-Identifier: MIT
#include "drives.h"
#include "util.h"
#include <dirent.h>
#include <sys/stat.h>
#include <cstdlib>

namespace mcs {

static const int kMaxDepth = 10;           // below a root
static const size_t kMaxDirs = 200000;     // a runaway tree (a huge sample library) stops the walk, not the MPC

std::vector<std::string> drive_roots() {
  std::vector<std::string> out;
  const char* env = getenv("MUSICCAT_MPC_ROOTS");
  std::string s = (env && *env) ? env : "/media:/nvme";
  size_t start = 0;
  while (start <= s.size()) {
    size_t end = s.find(':', start);
    if (end == std::string::npos) end = s.size();
    if (end > start) out.push_back(s.substr(start, end - start));
    start = end + 1;
  }
  return out;
}

static bool stat_file(const std::string& p, FileEntry& e) {
  struct stat st;
  if (stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return false;
  e.path = p;
  e.size = (uint64_t)st.st_size;
  e.mtime = (int64_t)st.st_mtime;
  return true;
}

static void walk(const std::string& dir, int depth, std::vector<FileEntry>& out, size_t& dirs,
                 const std::atomic<bool>* cancel) {
  if (depth > kMaxDepth || ++dirs > kMaxDirs || (cancel && cancel->load())) return;
  DIR* d = opendir(dir.c_str());
  if (!d) return;
  std::vector<std::string> subdirs;
  while (struct dirent* de = readdir(d)) {
    const std::string name = de->d_name;
    if (name.empty() || name[0] == '.') continue;
    const std::string p = dir + "/" + name;
    struct stat st;
    if (lstat(p.c_str(), &st) != 0 || S_ISLNK(st.st_mode)) continue;   // no symlinks: no loops
    if (S_ISDIR(st.st_mode)) {
      if (is_data_dir(name)) {
        static const char* kExts[] = {".wav", ".WAV", ".mp3", ".flac", ".aif", ".aiff"};
        for (const char* x : kExts) {
          FileEntry e;
          if (stat_file(p + "/Project Preview" + x, e)) { out.push_back(e); break; }
        }
      } else if (!is_skipped_dir(name)) {
        subdirs.push_back(p);
      }
      continue;
    }
    if (!S_ISREG(st.st_mode)) continue;
    if (lower(name).size() > 4 && lower(name).compare(name.size() - 4, 4, ".xpj") == 0) {
      out.push_back({p, (uint64_t)st.st_size, (int64_t)st.st_mtime});
    } else if (is_audio_name(name)) {
      out.push_back({p, (uint64_t)st.st_size, (int64_t)st.st_mtime});
    }
  }
  closedir(d);
  for (const std::string& s : subdirs) walk(s, depth + 1, out, dirs, cancel);
}

std::vector<FileEntry> list_drive_files(const std::vector<std::string>& roots, const std::atomic<bool>* cancel) {
  std::vector<FileEntry> out;
  size_t dirs = 0;
  for (const std::string& r : roots) walk(r, 0, out, dirs, cancel);
  return out;
}

}  // namespace mcs
