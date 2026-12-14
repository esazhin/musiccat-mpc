// SPDX-License-Identifier: MIT
// Copyright (c) 2026 the mpc-vst-liminal-amp contributors; adapted for MusicCat Catalog Sync (JSON POST, multipart upload)
/* http.h -- HTTPS with the device's own libcurl, loaded at run time (dlopen "libcurl.so.4") and only when first used:
 * the plugin never links against it, so it loads and passes audio on a system without it; only sync says
 * "Needs libcurl". Blocking calls: use them on a worker thread, never the audio thread. `cancel` (optional) is
 * checked during transfers and aborts them (removing the plugin mid-upload). */
#pragma once
#include <atomic>
#include <string>
#include <vector>

namespace mcs {

struct HttpResult {
  long status = 0;      // HTTP status; 0 when the request didn't complete
  std::string body;     // response body
  std::string error;    // transport error text, empty if the request completed
};

class Http {
 public:
  static bool available(std::string* why = nullptr);  // libcurl found and usable
  // body == nullptr: GET. Otherwise POST with that body and content_type (may be empty: no body).
  static HttpResult request(const std::string& url, const std::vector<std::string>& headers, const std::string* body,
                            const std::string& content_type, const std::atomic<bool>* cancel = nullptr,
                            long timeout_s = 30);
  // multipart/form-data POST of one file, sent as form field `field` with the file's base name
  static HttpResult upload(const std::string& url, const std::vector<std::string>& headers, const std::string& field,
                           const std::string& path, const std::atomic<bool>* cancel = nullptr);
  static std::string urlencode(const std::string& s);
};

}  // namespace mcs
