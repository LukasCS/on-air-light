#include "router.h"

#include <stdio.h>
#include <string.h>

namespace lamp {

namespace {

void setBody(Response* res, int code, const char* json) {
  res->code = code;
  snprintf(res->body, sizeof(res->body), "%s", json);
}

void setError(Response* res, int code, const char* message) {
  res->code = code;
  snprintf(res->body, sizeof(res->body), "{\"error\":\"%s\"}", message);
}

long ageSeconds(uint32_t ageMs) { return ageMs == UINT32_MAX ? -1L : static_cast<long>(ageMs / 1000u); }

}  // namespace

const char* reasonPhrase(int code) {
  switch (code) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 411: return "Length Required";
    case 413: return "Content Too Large";
    case 431: return "Request Header Fields Too Large";
    default: return "Internal Server Error";
  }
}

void errorResponse(int code, Response* res) { setError(res, code, reasonPhrase(code)); }

void route(const HttpRequest& req, LampState& state, uint32_t nowMs, const char* token, Response* res) {
  const char* path = req.path();
  const bool isGet = strcmp(req.method(), "GET") == 0;
  const bool isPost = strcmp(req.method(), "POST") == 0;

  if (strcmp(path, "/status") == 0) {
    if (!isGet) return setError(res, 405, "use GET");
    res->code = 200;
    snprintf(res->body, sizeof(res->body),
             "{\"stream\":\"%s\",\"ci\":\"%s\",\"streamAgeS\":%ld,\"ciAgeS\":%ld,\"liveForS\":%lu,\"uptimeS\":%lu}",
             toString(state.stream(nowMs)), toString(state.ci(nowMs)), ageSeconds(state.streamAgeMs(nowMs)),
             ageSeconds(state.ciAgeMs(nowMs)), static_cast<unsigned long>(state.liveForMs(nowMs) / 1000u),
             static_cast<unsigned long>(nowMs / 1000u));
    return;
  }

  const bool isStream = strcmp(path, "/stream") == 0;
  const bool isCi = strcmp(path, "/ci") == 0;
  if (!isStream && !isCi) return setError(res, 404, "no such path");
  if (!isPost) return setError(res, 405, "use POST");
  if (token != nullptr && token[0] != '\0' && (!req.hasToken() || !constantTimeEquals(req.token(), token))) {
    return setError(res, 401, "missing or wrong X-Lamp-Token");
  }

  char value[16];
  if (!jsonGetString(req.body(), req.bodyLength(), "state", value, sizeof(value))) {
    return setError(res, 400, "body must be a JSON object with a string field state");
  }

  if (isStream) {
    Stream s;
    if (!parseStream(value, &s)) return setError(res, 400, "state must be live or offline");
    state.setStream(s, nowMs);
  } else {
    Ci c;
    if (!parseCi(value, &c)) return setError(res, 400, "state must be running, passing, failing or unknown");
    state.setCi(c, nowMs);
  }
  setBody(res, 200, "{\"ok\":true}");
}

size_t formatResponse(const Response& res, char* out, size_t outSize) {
  size_t bodyLen = strlen(res.body);
  int n = snprintf(out, outSize,
                   "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %u\r\n"
                   "Cache-Control: no-store\r\nConnection: close\r\n\r\n%s",
                   res.code, reasonPhrase(res.code), static_cast<unsigned>(bodyLen), res.body);
  if (n < 0 || static_cast<size_t>(n) >= outSize) return 0;
  return static_cast<size_t>(n);
}

}  // namespace lamp
