# On-Air Light

ESP32 firmware for a desk lamp made from a ring of WS2812 LEDs. Most of the ring turns red while
the stream is live, and the last quarter shows the result of the newest GitHub Actions run.

**See it run:** https://lukascs.github.io/on-air-light/ plays back a real run of this firmware on
an emulated ESP32 (recorded 2026-12-17): the 16 LED colors over time, the requests sent to it and
its serial port. It is labelled on the page as a recording.

**The firmware has run, but only on an emulator.** On 2026-12-17 `src/main.cpp` was built for the
ESP32 and booted on Espressif's QEMU (`qemu-system-xtensa -machine esp32`, a free emulator of the
chip). It answered all 9 web API requests and showed every LED state correctly (12 of 12 checks,
below). It has **not** run on a real ESP32 board or LED ring yet: no board was bought, because this
round could not spend money. The lamp logic is plain C++17 in `lib/lamp_core` and was also tested
on a Linux PC.

The first compile found one bug: `main.cpp` called `setCACertBundle(nullptr)` to load the core's
certificate bundle for GitHub. That call does not compile on this core, and with a null bundle it
would remove the bundle instead of loading it, so the GitHub polling could not have connected. It is
now `useBuiltinCACertBundle()`, the call the core's `NetworkClientSecure` README gives.

## What this project shows

Embedded C++ for a microcontroller: firmware for the ESP32 with a small web API, a hand-written HTTP
parser with fixed buffers, LED patterns under a power budget, and code kept testable without the
board (host tests with sanitizers, fuzzing, a PC simulator, and a full run on an emulated chip).

## Run it (one command)

```
python tools/see_it_run.py
```

Needs Docker and git, no account and no board. It runs the host checks, the PlatformIO build, the
QEMU run and the ESP-IDF board build, prints each check, and exits with 0 when all pass.

## What the lamp shows

| Part of the ring | State | Light |
| --- | --- | --- |
| First three quarters | live | red, slowly breathing between 70% and 100% |
| | offline | off |
| | unknown (no news for 90 s, or never told) | one dim white dot going round every 4 s |
| Last quarter | passing | green |
| | failing | purple, blinking once a second |
| | running | one amber LED moving every 150 ms |
| | unknown (no news for 10 minutes) | off |

Each frame is scaled down if the ring's estimated current would pass the limit (450 mA in
`main.cpp`, under a USB 2.0 port's 500 mA). The "unknown" stream state exists so that a PC that
crashes cannot leave the light saying "live".

## Web API (port 80, also `http://on-air-light.local`)

```
GET  /status   {"stream":"live","ci":"passing","streamAgeS":12,"ciAgeS":40,"liveForS":600,"uptimeS":900}
POST /stream   {"state":"live"} or {"state":"offline"}
POST /ci       {"state":"running" | "passing" | "failing" | "unknown"}
```

When `LAMP_TOKEN` is set in `src/secrets.h`, POST requests need the header `X-Lamp-Token`.
Requests are parsed with fixed buffers (headers up to 1 KB, body up to 256 bytes); larger ones get
431 or 413, and chunked bodies get 411.

`tools/lamp.py` sends these from a PC or a CI job (Python standard library only):

```
python3 tools/lamp.py --token T heartbeat live --every 30   # run while streaming
python3 tools/lamp.py --token T stream offline
python3 tools/lamp.py --token T ci failing
python3 tools/lamp.py status
```

A GitHub Actions job on a self-hosted runner in the same network could end with:

```yaml
- if: always()
  run: python3 tools/lamp.py --url http://on-air-light.local --token ${{ secrets.LAMP_TOKEN }} ci ${{ job.status == 'success' && 'passing' || 'failing' }}
```

The firmware can also poll GitHub itself every 60 s: set `LAMP_GH_OWNER` and `LAMP_GH_REPO`.
GitHub's answer is 10 to 20 KB, so `GhRunsScanner` reads it one byte at a time and keeps only the
first run's `status` and `conclusion` (168 bytes of state on the test PC).

## Hardware

ESP32 dev board, 16-LED WS2812 ring, data in to GPIO 16 through a 330 ohm resistor, power from the
board's 5 V pin. These are the values in `src/main.cpp`; change `kLedPin` and `kLedCount` there.

## Build

```
cp src/secrets.example.h src/secrets.h    # fill in Wi-Fi and token
pio run -t upload                          # PlatformIO, ESP32 + Arduino framework
```

## Run on an emulated ESP32 (Espressif's QEMU)

```
python tools/qemu_run.py                                        # build, boot, drive the web API, check (needs Docker and git)
python tools/qemu_run.py --record site/recording/qemu-run.json  # also save the run for the replay page
```

`tools/qemu_run.py` clones the Arduino-ESP32 core, the mdns component and Adafruit NeoPixel at
pinned commits into `qemu/deps`, then in Espressif's ESP-IDF 6.1 Docker image (pinned by digest)
builds the firmware with `LAMP_QEMU` defined and boots it on QEMU. `tools/qemu_scenario.py` then
sends 9 requests through QEMU's emulated Ethernet port: status, stream live without the token,
stream live, CI running, failing, passing, a body over 256 bytes, stream offline, status.

QEMU emulates the processor, flash, serial port, timers and an Ethernet controller, but has no
Wi-Fi radio and no model of the RMT peripheral that clocks the WS2812 data out. So the QEMU build
changes two things, both behind `#ifdef LAMP_QEMU` (`src/qemu_board.h`, `src/qemu_board.cpp`):

- the network comes up on the emulated Ethernet port instead of Wi-Fi;
- `ring.show()` is skipped (on QEMU it never returns: the first try stopped at the first `show()`
  in `setup()`) and every second LED frame is printed on the serial port as `F <millis> <16 colors>`,
  with one `R <millis> <method> <path> <status>` line per request.

Everything else is the same code a board runs: the web server, the HTTP parser, the state, the LED
patterns and the current limit. The board build (no `LAMP_QEMU`: Wi-Fi, mDNS, RMT LED driver) also
compiles with the same ESP-IDF image (step 4 of `tools/see_it_run.py`).

Results of the run recorded on 2026-12-17 (`site/recording/qemu-run.json`), 12 of 12 checks:

| Check | Result |
| --- | --- |
| firmware builds for esp32 with `LAMP_QEMU` | image of 505,008 bytes |
| boots, web server up on emulated Ethernet | `ready at http://10.0.2.15/status` 3.2 s after QEMU started |
| status codes (HTTP side and the firmware's own serial log) | 200, 401, 200, 200, 200, 200, 413, 200, 200 |
| no news yet | one dim white dot going round (seen at 12 positions), CI quarter dark |
| stream live | 12 LEDs red, breathing between red levels 178 and 254 |
| CI running | one amber LED moving round the last quarter (positions 0 to 3) |
| CI failing | last quarter blinks purple and off |
| CI passing | last quarter green |
| stream offline | first three quarters dark, CI still green |
| frame rate | 880 frames in 35.2 s, 25.0 per second (every second frame of the loop) |
| current limit | highest estimated ring current 387 mA, under the 450 mA limit |

`python tools/prove.py` runs QEMU again and compares the new run with the numbers above (the image
size, request count and current must match; the frame rate and start time must be in range).

QEMU also prints three `E` lines at start: its Ethernet model cannot add a multicast address filter,
so mDNS (`on-air-light.local`) cannot be checked on QEMU.

## How it was tested

`scripts/check.sh` runs on Linux with g++ and needs no board:

1. **cppcheck** on all C++ files (warning, style, performance and portability checks): no findings.
2. **330 host checks** built with `-Wall -Wextra -Wconversion -Werror` and AddressSanitizer plus
   UndefinedBehaviorSanitizer. They cover the stale timeouts (including the 49.7-day wrap of
   `millis()`), every LED pattern, the current limit on 276,696 frames (every ring size from 4 to
   64 LEDs, 9 budgets, every state, 42 time steps), the HTTP parser fed in pieces of 1 byte to 4 KB,
   13 kinds of bad request, the token check, and the GitHub scanner on 6 hand-written answers
   (`test/fixtures`, made from GitHub's documented fields) fed in pieces of every size.
3. **Fuzzing:** 200,000 random or damaged HTTP requests and 30,000 damaged GitHub answers, with
   the sanitizers on. No crash and no out-of-bounds access.
4. **19 simulator checks:** `host/sim.cpp` runs the same `lamp_core` code behind a real TCP
   socket. The script drives it with curl and `tools/lamp.py` and reads the LED colors back.

Object sizes measured on the x86-64 test PC: `LampState` 16 bytes, `HttpRequest` 1,464 bytes,
`Response` 196 bytes, `GhRunsScanner` 168 bytes. None of the core code uses the heap.

`python tools/see_it_run.py` runs all of it on another machine in Docker, in four steps:
`scripts/check.sh` in `debian:bookworm` (g++ 12.2); `pio run -e esp32dev` with `src/secrets.example.h`
as the secrets file; the QEMU run above; and the board build with ESP-IDF 6.1. Each step prints its
checks; exit code 0 means all passed. GitHub Actions runs the same script on every push and
publishes `site/` to GitHub Pages.

On a laptop on 2026-12-11 the first two steps passed: cppcheck clean, the host checks, 200,000
fuzzed HTTP requests and 30,000 damaged GitHub answers with no crash, 19 simulator checks, and the
PlatformIO firmware build with Adafruit NeoPixel 1.16.0. It uses 53,716 of 327,680 bytes of RAM
(16.4%) and 1,014,792 of 1,310,720 bytes of flash (77.4%), most of it the Wi-Fi and TLS stacks and
the certificate bundle.

On 2026-12-17, on a Linux cloud machine whose network refused PlatformIO's package registry and
Debian's package servers:

- `python tools/see_it_run.py --skip-pio` passed the QEMU run (12 of 12) and the ESP-IDF board build
  (exit 0, no warnings in `main.cpp`, image of 1,012,416 bytes). Its step 1 could not install g++
  and cppcheck inside `debian:bookworm`, so it failed there for that reason only.
- `scripts/check.sh` was run directly on that machine instead (g++ 13.3.0) without its cppcheck step,
  because cppcheck was not installed: 330 host checks with 0 failed under the sanitizers, 200,000
  fuzzed HTTP requests and 30,000 damaged GitHub answers with no crash, 19 of 19 simulator checks.
- The PlatformIO build was not run there; it last passed on 2026-12-11.

## Tested with

| Tool | Version |
| --- | --- |
| ESP-IDF (Docker image `espressif/idf:v6.1`, pinned by digest in `tools/qemu_run.py`) | v6.1 |
| Espressif QEMU | 9.2.2 (esp_develop_9.2.2_20260417) |
| Xtensa compiler | xtensa-esp-elf-gcc 15.2.0 (esp-15.2.0_20251204) |
| Arduino-ESP32 (as an ESP-IDF component; also in PlatformIO espressif32 9.0.0) | 4.0.0 |
| mdns component (espressif/esp-protocols) | 1.16.1 |
| Adafruit NeoPixel | 1.16.0 |
| PlatformIO (2026-12-11 run) | espressif32 9.0.0 |
| Host checks | g++ 12.2 and cppcheck in `debian:bookworm` (2026-12-11); g++ 13.3.0 on Ubuntu 24.04 without cppcheck (2026-12-17) |
| Python | 3.13.18 |
| Docker | 29.10.1 |
| Chromium for the screenshots | Playwright 1.66.0 image |

## Not run yet

- A real ESP32 board and a real WS2812 ring: nothing here has been flashed. On a board, check that
  the LEDs show the same colors as the replay page and that the ring stays under 450 mA.
- Wi-Fi, mDNS (`on-air-light.local`) and the GitHub polling over TLS: QEMU has no Wi-Fi, and its
  Ethernet model cannot join the mDNS multicast group.
- The PlatformIO build and cppcheck in this round (the network refused their downloads; both passed
  on 2026-12-11). `python tools/see_it_run.py` on a normal network runs both.

## Layout

```
lib/lamp_core/src   state, LED frames, HTTP parser, router, GitHub scanner (no Arduino code)
src/main.cpp        ESP32 firmware (Wi-Fi, web server, GitHub polling, LEDs); ran on QEMU, not on a board
src/qemu_board.*    QEMU build only: emulated Ethernet, LED frames on the serial port
qemu/               ESP-IDF project that builds src/main.cpp (QEMU build and board build)
site/               replay page of the recorded QEMU run (GitHub Pages)
shots/              screenshots of the replay page
tools/qemu_run.py   build, boot on QEMU, drive the web API, check;  tools/prove.py  re-measure the numbers
host/sim.cpp        simulator for a PC;  host/sizes.cpp  prints object sizes
test/host           host tests;  test/fixtures  hand-written GitHub answers
tools/lamp.py       command-line sender
```

## License

MIT
