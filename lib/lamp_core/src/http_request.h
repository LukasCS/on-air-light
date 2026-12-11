// A small HTTP/1.1 request parser for the lamp's own web server. It takes bytes as they
// arrive, uses fixed buffers (no heap), and rejects anything larger than it needs.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace lamp {

class HttpRequest {
 public:
  static constexpr size_t kMaxHeaderBytes = 1024;
  static constexpr size_t kMaxBodyBytes = 256;
  static constexpr size_t kMaxPath = 64;
  static constexpr size_t kMaxToken = 64;

  enum class Status : uint8_t { NeedMore, Done, Error };

  // Feeds bytes. Returns Done once the whole request (headers and body) has arrived.
  // Bytes after the end of the request are ignored (the lamp closes each connection).
  Status feed(const char* data, size_t len);

  void reset();

  // Valid when feed() returned Error: 400, 405, 411, 413 or 431.
  int errorCode() const { return error_; }

  const char* method() const { return method_; }
  const char* path() const { return path_; }
  const char* token() const { return token_; }
  bool hasToken() const { return hasToken_; }
  const char* body() const { return body_; }
  size_t bodyLength() const { return bodyLen_; }

 private:
  Status fail(int code);
  Status parseHeaders();

  char head_[kMaxHeaderBytes + 1] = {0};
  size_t headLen_ = 0;
  bool headersDone_ = false;
  char method_[8] = {0};
  char path_[kMaxPath + 1] = {0};
  char token_[kMaxToken + 1] = {0};
  bool hasToken_ = false;
  char body_[kMaxBodyBytes + 1] = {0};
  size_t bodyLen_ = 0;
  size_t contentLength_ = 0;
  int error_ = 0;
  Status status_ = Status::NeedMore;
};

// Reads a string value from a flat JSON object, for example {"state": "live"}.
// Returns false when the key is missing, the value is not a string, or it does not fit.
// Handles whitespace and the escapes \" \\ \/ \n \t; other escapes make it return false.
bool jsonGetString(const char* json, size_t len, const char* key, char* out, size_t outSize);

// Compares two strings in time that does not depend on where they first differ.
bool constantTimeEquals(const char* a, const char* b);

}  // namespace lamp
