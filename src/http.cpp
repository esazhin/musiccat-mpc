// SPDX-License-Identifier: MIT
// Copyright (c) 2026 the mpc-vst-liminal-amp contributors; adapted for MusicCat Catalog Sync (JSON POST, multipart upload)
#include "http.h"
#include <dlfcn.h>
#include <cstdio>
#include <mutex>

namespace mcs {

// libcurl's stable ABI (curl/curl.h): option numbers are part of it and never change
enum : int {
  OPT_WRITEDATA = 10001, OPT_URL = 10002, OPT_POSTFIELDS = 10015, OPT_USERAGENT = 10018, OPT_HTTPHEADER = 10023,
  OPT_XFERINFODATA = 10057, OPT_MIMEPOST = 10269, OPT_WRITEFUNCTION = 20011, OPT_XFERINFOFUNCTION = 20219,
  OPT_TIMEOUT = 13, OPT_LOW_SPEED_LIMIT = 19, OPT_LOW_SPEED_TIME = 20, OPT_NOPROGRESS = 43, OPT_POST = 47,
  OPT_FOLLOWLOCATION = 52, OPT_POSTFIELDSIZE = 60, OPT_MAXREDIRS = 68, OPT_CONNECTTIMEOUT = 78, OPT_NOSIGNAL = 99,
};
enum : int { INFO_RESPONSE_CODE = 0x200002 };
enum : long { GLOBAL_DEFAULT = 3 };

typedef void CURL;
struct curl_slist;
struct curl_mime;
struct curl_mimepart;
static struct Curl {
  bool tried = false, ok = false;
  std::string why;
  int (*global_init)(long);
  CURL* (*easy_init)();
  int (*easy_setopt)(CURL*, int, ...);
  int (*easy_perform)(CURL*);
  int (*easy_getinfo)(CURL*, int, ...);
  void (*easy_cleanup)(CURL*);
  const char* (*easy_strerror)(int);
  curl_slist* (*slist_append)(curl_slist*, const char*);
  void (*slist_free_all)(curl_slist*);
  curl_mime* (*mime_init)(CURL*);
  curl_mimepart* (*mime_addpart)(curl_mime*);
  int (*mime_name)(curl_mimepart*, const char*);
  int (*mime_filedata)(curl_mimepart*, const char*);
  void (*mime_free)(curl_mime*);
} C;
static std::mutex load_mu;

static bool load() {
  std::lock_guard<std::mutex> lk(load_mu);
  if (C.tried) return C.ok;
  C.tried = true;
  void* h = nullptr;
  for (const char* name : {"libcurl.so.4", "libcurl.so", "libcurl-gnutls.so.4"})
    if ((h = dlopen(name, RTLD_NOW | RTLD_LOCAL))) break;
  if (!h) { C.why = "Needs libcurl"; return false; }
#define SYM(field, name) C.field = reinterpret_cast<decltype(C.field)>(dlsym(h, name)); if (!C.field) { C.why = "libcurl too old"; return false; }
  SYM(global_init, "curl_global_init") SYM(easy_init, "curl_easy_init") SYM(easy_setopt, "curl_easy_setopt")
  SYM(easy_perform, "curl_easy_perform") SYM(easy_getinfo, "curl_easy_getinfo") SYM(easy_cleanup, "curl_easy_cleanup")
  SYM(easy_strerror, "curl_easy_strerror") SYM(slist_append, "curl_slist_append") SYM(slist_free_all, "curl_slist_free_all")
  SYM(mime_init, "curl_mime_init") SYM(mime_addpart, "curl_mime_addpart") SYM(mime_name, "curl_mime_name")
  SYM(mime_filedata, "curl_mime_filedata") SYM(mime_free, "curl_mime_free")
#undef SYM
  if (C.global_init(GLOBAL_DEFAULT) != 0) { C.why = "libcurl init failed"; return false; }
  C.ok = true;
  return true;
}

bool Http::available(std::string* why) {
  bool ok = load();
  if (!ok && why) *why = C.why;
  return ok;
}

struct Sink {
  std::string body;
  size_t max = 8u << 20;  // API answers are small; refuse anything absurd
};
static size_t on_write(char* p, size_t sz, size_t n, void* ud) {
  Sink* s = (Sink*)ud;
  size_t len = sz * n;
  if (s->body.size() + len > s->max) return 0;
  s->body.append(p, len);
  return len;
}
static int on_progress(void* ud, long long, long long, long long, long long) {
  const std::atomic<bool>* cancel = (const std::atomic<bool>*)ud;
  return (cancel && cancel->load()) ? 1 : 0;  // non-zero aborts the transfer
}

// what each request type adds to the handle before it is performed
struct Setup {
  const std::string* body = nullptr;      // POST body
  curl_mime* mime = nullptr;              // multipart POST
  long timeout_s = 30;                    // 0 = none (uploads: the low-speed limit ends a stalled one)
};

static HttpResult perform(CURL* c, const std::string& url, const std::vector<std::string>& headers, const Setup& st,
                          const std::atomic<bool>* cancel) {
  HttpResult r;
  Sink sink;
  curl_slist* hl = nullptr;
  for (auto& hd : headers) hl = C.slist_append(hl, hd.c_str());
  C.easy_setopt(c, OPT_URL, url.c_str());
  C.easy_setopt(c, OPT_NOSIGNAL, 1L);
  C.easy_setopt(c, OPT_FOLLOWLOCATION, 0L);  // the API never redirects; a redirect would drop the POST body
  C.easy_setopt(c, OPT_MAXREDIRS, 0L);
  C.easy_setopt(c, OPT_CONNECTTIMEOUT, 15L);
  C.easy_setopt(c, OPT_TIMEOUT, st.timeout_s);
  C.easy_setopt(c, OPT_LOW_SPEED_LIMIT, 512L);  // under 512 B/s for 60 s: give up
  C.easy_setopt(c, OPT_LOW_SPEED_TIME, 60L);
  C.easy_setopt(c, OPT_USERAGENT, "MusicCat-Sync-for-MPC/1");
  if (hl) C.easy_setopt(c, OPT_HTTPHEADER, hl);
  if (st.body) {
    C.easy_setopt(c, OPT_POST, 1L);
    C.easy_setopt(c, OPT_POSTFIELDSIZE, (long)st.body->size());
    C.easy_setopt(c, OPT_POSTFIELDS, st.body->c_str());
  }
  if (st.mime) C.easy_setopt(c, OPT_MIMEPOST, st.mime);
  C.easy_setopt(c, OPT_WRITEFUNCTION, &on_write);
  C.easy_setopt(c, OPT_WRITEDATA, &sink);
  C.easy_setopt(c, OPT_NOPROGRESS, 0L);
  C.easy_setopt(c, OPT_XFERINFOFUNCTION, &on_progress);
  C.easy_setopt(c, OPT_XFERINFODATA, (void*)cancel);
  int rc = C.easy_perform(c);
  if (rc == 0) C.easy_getinfo(c, INFO_RESPONSE_CODE, &r.status);
  else r.error = (cancel && cancel->load()) ? "cancelled" : C.easy_strerror(rc);
  r.body = std::move(sink.body);
  if (hl) C.slist_free_all(hl);
  return r;
}

HttpResult Http::request(const std::string& url, const std::vector<std::string>& headers, const std::string* body,
                         const std::string& content_type, const std::atomic<bool>* cancel, long timeout_s) {
  HttpResult r;
  if (!load()) { r.error = C.why; return r; }
  CURL* c = C.easy_init();
  if (!c) { r.error = "libcurl init failed"; return r; }
  std::vector<std::string> h = headers;
  if (body && !content_type.empty()) h.push_back("Content-Type: " + content_type);
  Setup st;
  st.body = body;
  st.timeout_s = timeout_s;
  r = perform(c, url, h, st, cancel);
  C.easy_cleanup(c);
  return r;
}

HttpResult Http::upload(const std::string& url, const std::vector<std::string>& headers, const std::string& field,
                        const std::string& path, const std::atomic<bool>* cancel) {
  HttpResult r;
  if (!load()) { r.error = C.why; return r; }
  CURL* c = C.easy_init();
  if (!c) { r.error = "libcurl init failed"; return r; }
  curl_mime* m = C.mime_init(c);
  curl_mimepart* part = m ? C.mime_addpart(m) : nullptr;
  // curl_mime_filedata also sets the part's file name to the file's base name
  if (!part || C.mime_name(part, field.c_str()) != 0 || C.mime_filedata(part, path.c_str()) != 0) {
    r.error = "can't read " + path;
  } else {
    Setup st;
    st.mime = m;
    st.timeout_s = 0;
    r = perform(c, url, headers, st, cancel);
  }
  if (m) C.mime_free(m);
  C.easy_cleanup(c);
  return r;
}

std::string Http::urlencode(const std::string& s) {
  static const char* hexd = "0123456789ABCDEF";
  std::string o;
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
        c == '.' || c == '~')
      o += (char)c;
    else { o += '%'; o += hexd[c >> 4]; o += hexd[c & 15]; }
  }
  return o;
}

}  // namespace mcs
