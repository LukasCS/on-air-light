// Board layer for running this firmware on Espressif's QEMU (qemu-system-xtensa -machine esp32).
//
// QEMU emulates the ESP32 CPU, flash, UART, timers and an OpenCores Ethernet MAC (open_eth). It has
// no Wi-Fi radio and no RMT peripheral, which is what drives the WS2812 data line. So when the
// firmware is built with LAMP_QEMU:
//   - the network comes up on the emulated Ethernet port instead of Wi-Fi. The web server in
//     main.cpp is the same WiFiServer; it listens on every network interface, so nothing else in
//     the request path changes.
//   - every second LED frame (25 per second) is also printed on the serial port as
//     "F <millis> <rrggbb x 16>", so a recording of the serial port shows what the ring would show.
//   - each served request is printed as "R <method> <path> <status>".
// The PlatformIO build for a real board does not define LAMP_QEMU and does not compile any of this.
#pragma once
#ifdef LAMP_QEMU
#include <stddef.h>
#include <stdint.h>

#include "led_frame.h"

namespace qemu_board {

// Starts the emulated Ethernet port and DHCP. Returns false when the driver did not start.
bool networkBegin();
// True once DHCP gave the port an address.
bool networkUp();
// The address as text, "0.0.0.0" before DHCP answered.
const char* localIp();
// Prints the frame when at least kFrameReportMs passed since the last printed frame.
void reportFrame(uint32_t nowMs, const lamp::Rgb* frame, size_t n);
// Prints one served request.
void reportRequest(const char* method, const char* path, int status);

constexpr uint32_t kFrameReportMs = 40;

}  // namespace qemu_board
#endif  // LAMP_QEMU
