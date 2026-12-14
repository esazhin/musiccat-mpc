// SPDX-License-Identifier: MIT
/* drives.h -- list the files the planner needs from the MPC's drives (worker thread only).
 * Roots: /media (cards, USB drives, older units' internal drive) and /nvme (the MPC Live III's internal drive);
 * MUSICCAT_MPC_ROOTS (colon separated) replaces them for tests. Only .xpj and audio files are returned; a
 * "[ProjectData]" folder is never listed, only its "Project Preview.<audio>" looked up. */
#pragma once
#include <atomic>
#include <string>
#include <vector>
#include "planner.h"

namespace mcs {
std::vector<std::string> drive_roots();
std::vector<FileEntry> list_drive_files(const std::vector<std::string>& roots, const std::atomic<bool>* cancel);
}  // namespace mcs
