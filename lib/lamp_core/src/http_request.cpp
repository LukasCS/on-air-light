#include "http_request.h"

#include <ctype.h>
#include <string.h>

namespace lamp {

namespace {

bool headerNameIs(const char* line, size_t nameLen, const char* want) {
  if (strlen(want) != nameLen) return false;
  for (size_t i = 0; i < nameLen; ++i) {
    if (tolower(static_cast<unsigned char>(line[i])) != tolower(static_cast<unsigned char>(want[i]))) return false;
  }
  return true;
}

}  // namespace

void HttpRequest::reset() { *this = HttpRequest(); }

HttpRequest::Status HttpRequest::fail(int code) {
  error_ = code;
  status_ = Status::Error;
  return status_;
}

HttpRequest::Status HttpRequest::feed(const char* data, size_t len) {
  if (status_ != Status::NeedMore) return status_;
  size_t i = 0;
  while (!headersDone_ && i < len) {
    if (headLen_ >= kMaxHeaderBytes) return fail(431);
    head_[headLen_++] = data[i++];
    if (headLen_ >= 4 && memcmp(head_ + headLen_ - 4, "\r\n\r\n", 4) == 0) {
      head_[headLen_] = '\0';
      headersDone_ = true;
      if (parseHeaders() == Status::Error) return status_;
    }
  }
  if (!headersDone_) return status_;

  size_t want = contentLength_ - bodyLen_;
  size_t take = len - i < want ? len - i : want;
  memcpy(body_ + bodyLen_, data + i, take);
  bodyLen_ += take;
  body_[bodyLen_] = '\0';
  if (bodyLen_ == contentLength_) status_ = Status::Done;
  return status_;
}

HttpRequest::Status HttpRequest::parseHeaders() {
  // Request line: METHOD SP PATH SP HTTP/1.x CRLF
  char* lineEnd = strstr(head_, "\r\n");
  if (lineEnd == nullptr) return fail(400);
  char* sp1 = static_cast<char*>(memchr(head_, ' ', static_cast<size_t>(lineEnd - head_)));
  if (sp1 == nullptr) return fail(400);
  size_t methodLen = static_cast<size_t>(sp1 - head_);
  if (methodLen == 0 || methodLen >= sizeof(method_)) return fail(405);
  memcpy(method_, head_, methodLen);
  for (size_t k = 0; k < methodLen; ++k) {
    if (!isupper(static_cast<unsigned char>(method_[k]))) return fail(400);
  }
  char* pathStart = sp1 + 1;
  const char* sp2 = static_cast<const char*>(memchr(pathStart, ' ', static_cast<size_t>(lineEnd - pathStart)));
  if (sp2 == nullptr || sp2 == pathStart || *pathStart != '/') return fail(400);
  if (strncmp(sp2 + 1, "HTTP/1.", 7) != 0) return fail(400);
  size_t pathLen = static_cast<size_t>(sp2 - pathStart);
  const char* query = static_cast<const char*>(memchr(pathStart, '?', pathLen));
  if (query != nullptr) pathLen = static_cast<size_t>(query - pathStart);
  if (pathLen > kMaxPath) return fail(400);
  memcpy(path_, pathStart, pathLen);
  path_[pathLen] = '\0';

  bool sawLength = false;
  char* line = lineEnd + 2;
  while (true) {
    char* end = strstr(line, "\r\n");
    if (end == nullptr) return fail(400);
    if (end == line) break;  // blank line: end of headers
    char* colon = static_cast<char*>(memchr(line, ':', static_cast<size_t>(end - line)));
    if (colon == nullptr) return fail(400);
    size_t nameLen = static_cast<size_t>(colon - line);
    const char* value = colon + 1;
    size_t valueLen = static_cast<size_t>(end - value);
    while (valueLen > 0 && (value[0] == ' ' || value[0] == '\t')) {
      ++value;
      --valueLen;
    }
    while (valueLen > 0 && (value[valueLen - 1] == ' ' || value[valueLen - 1] == '\t')) --valueLen;

    if (headerNameIs(line, nameLen, "Content-Length")) {
      if (valueLen == 0 || valueLen > 9) return fail(400);
      size_t n = 0;
      for (size_t k = 0; k < valueLen; ++k) {
        if (!isdigit(static_cast<unsigned char>(value[k]))) return fail(400);
        n = n * 10 + static_cast<size_t>(value[k] - '0');
      }
      if (sawLength && n != contentLength_) return fail(400);
      if (n > kMaxBodyBytes) return fail(413);
      contentLength_ = n;
      sawLength = true;
    } else if (headerNameIs(line, nameLen, "Transfer-Encoding")) {
      return fail(411);  // chunked bodies are not supported; send Content-Length
    } else if (headerNameIs(line, nameLen, "X-Lamp-Token")) {
      if (valueLen > kMaxToken) return fail(400);
      memcpy(token_, value, valueLen);
      token_[valueLen] = '\0';
      hasToken_ = true;
    }
    line = end + 2;
  }

  if (!sawLength && strcmp(method_, "POST") == 0) return fail(411);
  if (contentLength_ == 0) status_ = Status::Done;
  return status_;
}

bool jsonGetString(const char* json, size_t len, const char* key, char* out, size_t outSize) {
  if (outSize == 0) return false;
  const size_t keyLen = strlen(key);
  size_t i = 0;
  auto skipWs = [&]() {
    while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
  };
  // Reads a JSON string starting at json[i] == '"' into buf. Returns its length or -1.
  auto readString = [&](char* buf, size_t bufSize) -> long {
    if (i >= len || json[i] != '"') return -1;
    ++i;
    size_t n = 0;
    while (i < len) {
      char c = json[i++];
      if (c == '"') {
        if (buf != nullptr) buf[n] = '\0';
        return static_cast<long>(n);
      }
      if (static_cast<unsigned char>(c) < 0x20) return -1;
      if (c == '\\') {
        if (i >= len) return -1;
        char e = json[i++];
        switch (e) {
          case '"': case '\\': case '/': c = e; break;
          case 'n': c = '\n'; break;
          case 't': c = '\t'; break;
          default: return -1;
        }
      }
      if (buf != nullptr) {
        if (n + 1 >= bufSize) return -1;
        buf[n] = c;
      }
      ++n;
    }
    return -1;
  };

  skipWs();
  if (i >= len || json[i] != '{') return false;
  ++i;
  char name[32];
  while (true) {
    skipWs();
    if (i < len && json[i] == '}') return false;
    long nameLen = readString(name, sizeof(name));
    bool nameFits = nameLen >= 0;
    if (!nameFits) {
      return false;  // keys longer than 31 bytes are not used by the lamp
    }
    skipWs();
    if (i >= len || json[i] != ':') return false;
    ++i;
    skipWs();
    if (i >= len) return false;
    bool match = static_cast<size_t>(nameLen) == keyLen && memcmp(name, key, keyLen) == 0;
    if (json[i] == '"') {
      if (match) return readString(out, outSize) >= 0;
      if (readString(nullptr, 0) < 0) return false;
    } else {
      if (match) return false;  // the key is there but its value is not a string
      // Skip a number, true, false or null. Nested objects and arrays are not supported.
      while (i < len && json[i] != ',' && json[i] != '}') {
        if (json[i] == '{' || json[i] == '[' || json[i] == '"') return false;
        ++i;
      }
    }
    skipWs();
    if (i < len && json[i] == ',') {
      ++i;
      continue;
    }
    return false;
  }
}

bool constantTimeEquals(const char* a, const char* b) {
  size_t la = strlen(a);
  size_t lb = strlen(b);
  unsigned char diff = static_cast<unsigned char>(la != lb);
  size_t n = la > lb ? la : lb;
  for (size_t i = 0; i < n; ++i) {
    unsigned char ca = i < la ? static_cast<unsigned char>(a[i]) : 0;
    unsigned char cb = i < lb ? static_cast<unsigned char>(b[i]) : 0;
    diff |= static_cast<unsigned char>(ca ^ cb);
  }
  return diff == 0;
}

}  // namespace lamp
