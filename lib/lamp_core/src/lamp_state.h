// Lamp state: what the stream and the CI build are doing, and when each was last heard.
// All times are milliseconds from millis(). Differences use unsigned subtraction, so the
// 49.7-day wrap of millis() does not break the stale checks.
#pragma once
#include <stdint.h>

namespace lamp {

enum class Stream : uint8_t { Unknown, Offline, Live };
enum class Ci : uint8_t { Unknown, Running, Passing, Failing };

// The PC sends stream status at least every 30 s. After 90 s without news the lamp stops
// claiming "live", so a crashed PC cannot leave the light on.
constexpr uint32_t kStreamStaleMs = 90u * 1000u;
// The lamp polls GitHub every 60 s. After 10 minutes without a good answer, CI shows unknown.
constexpr uint32_t kCiStaleMs = 10u * 60u * 1000u;

const char* toString(Stream s);
const char* toString(Ci c);
bool parseStream(const char* text, Stream* out);
bool parseCi(const char* text, Ci* out);

class LampState {
 public:
  void setStream(Stream s, uint32_t nowMs);
  void setCi(Ci c, uint32_t nowMs);

  // The value to show now: Unknown when nothing was heard or the last news is too old.
  Stream stream(uint32_t nowMs) const;
  Ci ci(uint32_t nowMs) const;

  // Milliseconds since the last update, or UINT32_MAX when there has been none.
  uint32_t streamAgeMs(uint32_t nowMs) const;
  uint32_t ciAgeMs(uint32_t nowMs) const;

  // How long the stream has been live, 0 when it is not live now.
  uint32_t liveForMs(uint32_t nowMs) const;

 private:
  Stream stream_ = Stream::Unknown;
  Ci ci_ = Ci::Unknown;
  bool streamSeen_ = false;
  bool ciSeen_ = false;
  uint32_t streamAt_ = 0;
  uint32_t ciAt_ = 0;
  uint32_t liveSince_ = 0;
};

}  // namespace lamp
