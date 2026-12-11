// The lamp's web API.
//   GET  /status   {"stream":"live","ci":"passing","streamAgeS":12,"ciAgeS":40,"liveForS":600,"uptimeS":900}
//   POST /stream   {"state":"live"} or {"state":"offline"}
//   POST /ci       {"state":"running" | "passing" | "failing" | "unknown"}
// When a token is set, POST requests need the header X-Lamp-Token with that value.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "http_request.h"
#include "lamp_state.h"

namespace lamp {

struct Response {
  int code = 500;
  char body[192] = {0};
};

// Handles a request that HttpRequest finished parsing.
void route(const HttpRequest& req, LampState& state, uint32_t nowMs, const char* token, Response* res);

// Builds the response for a request that HttpRequest rejected.
void errorResponse(int code, Response* res);

// Writes "HTTP/1.1 <code> <reason>\r\n...headers...\r\n\r\n<body>" into out.
// Returns the length, or 0 if it does not fit.
size_t formatResponse(const Response& res, char* out, size_t outSize);

const char* reasonPhrase(int code);

}  // namespace lamp
