#include "lamp_state.h"

#include <string.h>

namespace lamp {

const char* toString(Stream s) {
  switch (s) {
    case Stream::Offline: return "offline";
    case Stream::Live: return "live";
    default: return "unknown";
  }
}

const char* toString(Ci c) {
  switch (c) {
    case Ci::Running: return "running";
    case Ci::Passing: return "passing";
    case Ci::Failing: return "failing";
    default: return "unknown";
  }
}

bool parseStream(const char* text, Stream* out) {
  if (strcmp(text, "live") == 0) { *out = Stream::Live; return true; }
  if (strcmp(text, "offline") == 0) { *out = Stream::Offline; return true; }
  return false;
}

bool parseCi(const char* text, Ci* out) {
  if (strcmp(text, "running") == 0) { *out = Ci::Running; return true; }
  if (strcmp(text, "passing") == 0) { *out = Ci::Passing; return true; }
  if (strcmp(text, "failing") == 0) { *out = Ci::Failing; return true; }
  if (strcmp(text, "unknown") == 0) { *out = Ci::Unknown; return true; }
  return false;
}

void LampState::setStream(Stream s, uint32_t nowMs) {
  bool wasLive = stream(nowMs) == Stream::Live;
  if (s == Stream::Live && !wasLive) liveSince_ = nowMs;
  stream_ = s;
  streamAt_ = nowMs;
  streamSeen_ = true;
}

void LampState::setCi(Ci c, uint32_t nowMs) {
  ci_ = c;
  ciAt_ = nowMs;
  ciSeen_ = true;
}

Stream LampState::stream(uint32_t nowMs) const {
  if (!streamSeen_ || static_cast<uint32_t>(nowMs - streamAt_) > kStreamStaleMs) return Stream::Unknown;
  return stream_;
}

Ci LampState::ci(uint32_t nowMs) const {
  if (!ciSeen_ || static_cast<uint32_t>(nowMs - ciAt_) > kCiStaleMs) return Ci::Unknown;
  return ci_;
}

uint32_t LampState::streamAgeMs(uint32_t nowMs) const {
  return streamSeen_ ? static_cast<uint32_t>(nowMs - streamAt_) : UINT32_MAX;
}

uint32_t LampState::ciAgeMs(uint32_t nowMs) const {
  return ciSeen_ ? static_cast<uint32_t>(nowMs - ciAt_) : UINT32_MAX;
}

uint32_t LampState::liveForMs(uint32_t nowMs) const {
  return stream(nowMs) == Stream::Live ? static_cast<uint32_t>(nowMs - liveSince_) : 0;
}

}  // namespace lamp
