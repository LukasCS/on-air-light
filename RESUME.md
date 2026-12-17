On-Air Light - ESP32 firmware for a stream and CI status lamp, run on an emulated ESP32 | C++17, ESP32, ESP-IDF, Arduino, QEMU, Python

- Built ESP32 firmware with a token-protected web API, a fixed-buffer HTTP parser and a 16-LED WS2812 ring kept under a 450 mA budget, covered by 330 host checks under AddressSanitizer and UndefinedBehaviorSanitizer and 230,000 fuzzed inputs with no crash.
- Ran the unchanged firmware logic on Espressif's QEMU (emulated ESP32) with emulated Ethernet: 9 of 9 web requests answered and 12 of 12 LED-state checks passed, at 25 printed frames per second and a highest estimated current of 387 mA.
- Published a replay page of that recorded run and automated the build, the QEMU run and the board build in Docker and GitHub Actions.

Skills: embedded C++, ESP32 (ESP-IDF, Arduino core), WS2812 LEDs, HTTP and REST on a microcontroller, emulation with QEMU, sanitizers and fuzzing, Docker, GitHub Actions.
