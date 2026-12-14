// SPDX-License-Identifier: MIT
/* util.h -- small pure helpers: SHA-256 (from mpc-vst-liminal-amp's pkce.cpp, MIT), hex, random tokens, and just
 * enough JSON for the MusicCat API (escape a string; read one top-level string or number field). */
#pragma once
#include <cstdint>
#include <string>

namespace mcs {
std::string sha256(const std::string& data);   // 32 raw bytes
std::string hex(const std::string& bytes);
std::string random_token(int bytes);           // hex of `bytes` random bytes from /dev/urandom ("" on failure)
std::string json_escape(const std::string& s); // with the quotes
// the value of "key" in a flat JSON object (string unescaped, or a number/true/false as written); "" if absent.
// Nested objects are searched too (first match wins), which is enough for {"user": {"email": ...}}.
std::string json_field(const std::string& json, const std::string& key);
std::string lower(std::string s);
}  // namespace mcs
