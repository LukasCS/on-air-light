# On-Air Light

ESP32 firmware for a desk lamp made from a ring of WS2812 LEDs. Most of the ring turns red while
the stream is live, and the last quarter shows the result of the newest GitHub Actions run.

**Nothing in this repository has run on a real ESP32 or LED ring yet.** The lamp logic is plain
C++17 in `lib/lamp_core` and was tested on a Linux PC (details below). `src/main.cpp`, the
Arduino glue that connects that logic to Wi-Fi, the web server and the LEDs, now compiles for the
ESP32 (PlatformIO, espressif32 9.0.0 with Arduino-ESP32 4.0.0, on 2026-12-11), but it has not run
on a board. Flashing a board and watching the LEDs is the next step.

The first compile found one bug: `main.cpp` called `setCACertBundle(nullptr)` to load the core's
certificate bundle for GitHub. That call does not compile on this core, and with a null bundle it
would remove the bundle instead of loading it, so the GitHub polling could not have connected. It is
now `useBuiltinCACertBundle()`, the call the core's `NetworkClientSecure` README gives.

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

`python tools/see_it_run.py` repeats this on another machine in Docker: `scripts/check.sh` in
`debian:bookworm` (g++ 12.2), then `pio run -e esp32dev` with `src/secrets.example.h` as the secrets
file. On a laptop on 2026-12-11 both passed: cppcheck clean, the host checks, 200,000 fuzzed HTTP
requests and 30,000 damaged GitHub answers with no crash, 19 simulator checks, and the firmware
built with Adafruit NeoPixel 1.16.0. It uses 53,716 of 327,680 bytes of RAM (16.4%) and 1,014,792
of 1,310,720 bytes of flash (77.4%), most of it the Wi-Fi and TLS stacks and the certificate bundle.
GitHub Actions runs the same script on every push.

## Layout

```
lib/lamp_core/src   state, LED frames, HTTP parser, router, GitHub scanner (no Arduino code)
src/main.cpp        ESP32 firmware (Wi-Fi, web server, GitHub polling, LEDs); compiles, not run on a board
host/sim.cpp        simulator for a PC;  host/sizes.cpp  prints object sizes
test/host           host tests;  test/fixtures  hand-written GitHub answers
tools/lamp.py       command-line sender
```

## License

MIT
