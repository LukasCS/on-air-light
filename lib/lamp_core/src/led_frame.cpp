#include "led_frame.h"

namespace lamp {

namespace {

constexpr Rgb kOff{0, 0, 0};
constexpr Rgb kRed{255, 0, 0};
constexpr Rgb kGreen{0, 200, 0};
constexpr Rgb kPurple{170, 0, 255};
constexpr Rgb kAmber{255, 120, 0};
constexpr Rgb kDimWhite{24, 24, 24};

Rgb scale(Rgb c, uint32_t num, uint32_t den) {
  return Rgb{static_cast<uint8_t>(c.r * num / den), static_cast<uint8_t>(c.g * num / den),
             static_cast<uint8_t>(c.b * num / den)};
}

// Triangle wave from 0 to 1000 and back over periodMs, so no floating point is needed.
uint32_t triangle(uint32_t nowMs, uint32_t periodMs) {
  uint32_t t = nowMs % periodMs;
  uint32_t half = periodMs / 2;
  return t < half ? t * 1000u / half : (periodMs - t) * 1000u / half;
}

}  // namespace

size_t ciZoneStart(size_t n) { return n - n / 4; }

uint32_t estimateMilliamps(const Rgb* leds, size_t n, const RenderOptions& opt) {
  uint32_t channelSum = 0;
  for (size_t i = 0; i < n; ++i) channelSum += leds[i].r + leds[i].g + leds[i].b;
  return channelSum * opt.milliampsPerChannel / 255u + static_cast<uint32_t>(n) * opt.idleMilliampsPerLed;
}

bool render(Stream stream, Ci ci, uint32_t nowMs, Rgb* out, size_t n, const RenderOptions& opt) {
  if (n < kMinLeds || n > kMaxLeds) return false;
  const size_t ciStart = ciZoneStart(n);

  for (size_t i = 0; i < ciStart; ++i) {
    switch (stream) {
      case Stream::Live:
        out[i] = scale(kRed, 700u + 300u * triangle(nowMs, 3000) / 1000u, 1000u);
        break;
      case Stream::Unknown:
        out[i] = (i == (nowMs / (4000u / ciStart)) % ciStart) ? kDimWhite : kOff;
        break;
      default:
        out[i] = kOff;
        break;
    }
  }

  const size_t ciLen = n - ciStart;
  for (size_t i = ciStart; i < n; ++i) {
    switch (ci) {
      case Ci::Passing: out[i] = kGreen; break;
      case Ci::Failing: out[i] = (nowMs % 1000u) < 500u ? kPurple : kOff; break;
      case Ci::Running: out[i] = (i - ciStart == (nowMs / 150u) % ciLen) ? kAmber : kOff; break;
      default: out[i] = kOff; break;
    }
  }

  if (opt.maxBrightness < 255) {
    for (size_t i = 0; i < n; ++i) out[i] = scale(out[i], opt.maxBrightness, 255);
  }

  // Current limit: if the frame would draw too much, scale it down and check again
  // (integer rounding can leave it a little high after one pass).
  const uint32_t idle = static_cast<uint32_t>(n) * opt.idleMilliampsPerLed;
  for (int pass = 0; pass < 4; ++pass) {
    uint32_t ma = estimateMilliamps(out, n, opt);
    if (ma <= opt.maxMilliamps) break;
    if (opt.maxMilliamps <= idle) {
      for (size_t i = 0; i < n; ++i) out[i] = kOff;
      break;
    }
    uint32_t budget = opt.maxMilliamps - idle;
    uint32_t used = ma - idle;
    for (size_t i = 0; i < n; ++i) out[i] = scale(out[i], budget, used + 1);
  }
  return true;
}

}  // namespace lamp
