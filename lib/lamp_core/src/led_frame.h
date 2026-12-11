// Turns the lamp state into colors for a ring of WS2812 LEDs.
//
// The first three quarters of the ring show the stream:
//   live     red, slowly breathing between 70% and 100%
//   offline  off
//   unknown  one dim white dot that goes round once every 4 s (the lamp is waiting for news)
// The last quarter shows CI:
//   passing  green
//   failing  purple, blinking once a second
//   running  amber, one LED lit at a time, moving every 150 ms
//   unknown  off
// Every frame is then scaled so the ring's estimated current stays under a limit.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "lamp_state.h"

namespace lamp {

struct Rgb {
  uint8_t r, g, b;
};

struct RenderOptions {
  uint8_t maxBrightness = 255;     // 0..255, applied to every channel
  uint16_t maxMilliamps = 500;     // budget for the whole ring (USB 2.0 port gives 500 mA)
  uint8_t milliampsPerChannel = 20;  // one channel at 255 draws about this much
  uint8_t idleMilliampsPerLed = 1;   // a WS2812 draws about 1 mA while dark
};

constexpr size_t kMinLeds = 4;
constexpr size_t kMaxLeds = 64;

// Index of the first CI LED for a ring of n LEDs.
size_t ciZoneStart(size_t n);

// Estimated current of a frame in milliamps, with the same model render() uses.
uint32_t estimateMilliamps(const Rgb* leds, size_t n, const RenderOptions& opt);

// Fills out[0..n). Returns false (and leaves out untouched) when n is outside kMinLeds..kMaxLeds.
bool render(Stream stream, Ci ci, uint32_t nowMs, Rgb* out, size_t n, const RenderOptions& opt);

}  // namespace lamp
