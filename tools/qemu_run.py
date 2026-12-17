"""Runs the real On-Air Light firmware on an emulated ESP32 (Espressif's QEMU) and checks what it does.

    python tools/qemu_run.py                                   build, boot, drive it over HTTP, check
    python tools/qemu_run.py --record site/recording/qemu-run.json   also save the run for the replay page

Needs Docker and git. No account, login or board:
1. Clones the Arduino-ESP32 core 4.0.0, the mdns component and Adafruit NeoPixel 1.16.0 into qemu/deps at the
   commits pinned in DEPS (public GitHub repositories).
2. In Espressif's ESP-IDF 6.1 Docker image (pinned by digest; it contains the toolchain and Espressif's QEMU
   fork), builds src/main.cpp with LAMP_QEMU for the esp32 target, makes a 4 MB flash image and boots it with
   qemu-system-xtensa -machine esp32. QEMU's emulated Ethernet port (open_eth) is forwarded to port 18080.
3. tools/qemu_scenario.py sends the web API requests (stream live, CI running, failing, passing, a request
   that is too big, stream offline) while the serial port is written to a file.
4. Back here, the LED frames the firmware printed are checked against what each state must show.

QEMU has no Wi-Fi radio and no RMT peripheral (the WS2812 data line), so the QEMU build uses the emulated
Ethernet port and prints each LED frame on the serial port; see src/qemu_board.h. Exit code 0 = every check passed.
"""
import argparse
import datetime
import json
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
IMAGE = "espressif/idf:v6.1@sha256:81893c71bb5e570088901f21def8684c25cd2a9020281bd01b843a7655edb18c"
# (folder under qemu/deps, repository, tag, commit, sparse path or None)
DEPS = [
    ("arduino", "https://github.com/espressif/arduino-esp32", "4.0.0", "bc8ab15634eb0402d39e1e259a5a4a29be3e6e1c", None),
    ("esp-protocols", "https://github.com/espressif/esp-protocols", "mdns-v1.16.1",
     "890f820c0d7768fe561adc9d3e39591a160d86b6", "components/mdns"),
    ("neopixel", "https://github.com/adafruit/Adafruit_NeoPixel", "1.16.0", "3a8bb927cfe1106f7c66856b18a5fbd7fedffa45", None),
]
TOKEN = "qemu-demo-token"
STREAM_LEDS, CI_LEDS = 12, 4

INSIDE = r"""
set -o pipefail
mkdir /w && cd /src && tar --exclude=./.pio --exclude=./qemu/build --exclude=./build -cf - . | tar --no-same-owner -xf - -C /w && cd /w
sed -e 's/your-wifi-name//; s/your-wifi-password//; s/change-me/__TOKEN__/' src/secrets.example.h > src/secrets.h
. /opt/esp/idf/export.sh >/dev/null 2>&1
export IDF_COMPONENT_MANAGER=0
cd qemu
idf.py set-target esp32 > /out/build.log 2>&1 && idf.py build >> /out/build.log 2>&1
echo "build exit $?"
stat -c %s build/on_air_light_qemu.bin > /out/app-size.txt
qemu-system-xtensa --version | head -1 > /out/qemu-version.txt
xtensa-esp32-elf-gcc --version | head -1 > /out/gcc-version.txt
cd build && python -m esptool --chip esp32 merge-bin --fill-flash-size 4MB -o /tmp/flash.bin @flash_args > /out/merge.log 2>&1
qemu-system-xtensa -nographic -machine esp32 -m 4M -drive file=/tmp/flash.bin,if=mtd,format=raw \
  -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:18080-:80 -serial file:/out/serial.log -monitor none > /out/qemu.log 2>&1 &
Q=$!
python3 -I /w/tools/qemu_scenario.py /out/serial.log /out/events.json 18080
echo "scenario exit $?"
kill $Q
"""

results = []


def check(name, good, detail=""):
    results.append((name, bool(good), detail))
    print(("ok   " if good else "FAIL ") + name, ("(" + detail + ")") if detail else "", flush=True)


def git(*args, cwd=None):
    return subprocess.run(["git", "-c", "core.autocrlf=false", "-c", "advice.detachedHead=false", *args],
                          cwd=cwd, capture_output=True, text=True, encoding="utf-8", errors="replace")


def ensure_deps():
    deps = ROOT / "qemu" / "deps"
    deps.mkdir(parents=True, exist_ok=True)
    for folder, url, tag, commit, sparse in DEPS:
        where = deps / folder
        if (where / ".git").exists() and git("rev-parse", "HEAD", cwd=where).stdout.strip() == commit:
            continue
        if where.exists():
            print(f"qemu/deps/{folder} is at another commit; delete it and run again", flush=True)
            return False
        args = ["clone", "-q", "--depth", "1", "--branch", tag]
        if sparse:
            args += ["--filter=blob:none", "--sparse"]
        ran = git(*args, url, str(where))
        if ran.returncode != 0:
            print(ran.stderr, flush=True)
            return False
        if sparse:
            git("sparse-checkout", "set", sparse, cwd=where)
        got = git("rev-parse", "HEAD", cwd=where).stdout.strip()
        if got != commit:
            print(f"{url} {tag} is at {got}, expected {commit}", flush=True)
            return False
    return True


def parse_serial(text):
    frames, requests, log = [], [], []
    for line in text.splitlines():
        line = line.strip("\r\x00")
        m = re.match(r"^F (\d+) ([0-9a-f]+)$", line)
        if m:
            frames.append((int(m.group(1)), m.group(2)))
            continue
        m = re.match(r"^R (\d+) (\S+) (\S+) (\d+)$", line)
        if m:
            requests.append((int(m.group(1)), m.group(2), m.group(3), int(m.group(4))))
            continue
        if line:
            log.append(line)
    return frames, requests, log


def leds(hexframe):
    return [tuple(int(hexframe[i + k:i + k + 2], 16) for k in (0, 2, 4)) for i in range(0, len(hexframe), 6)]


def stream_class(px):
    zone = px[:STREAM_LEDS]
    lit = [c for c in zone if c != (0, 0, 0)]
    if not lit:
        return "off"
    if len(lit) == STREAM_LEDS and all(r > 0 and g == 0 and b == 0 for r, g, b in zone):
        return "red"
    if len(lit) == 1 and lit[0][0] == lit[0][1] == lit[0][2]:
        return "dot"
    return "other"


def ci_class(px):
    zone = px[STREAM_LEDS:STREAM_LEDS + CI_LEDS]
    lit = [c for c in zone if c != (0, 0, 0)]
    if not lit:
        return "off"
    if len(lit) == CI_LEDS and all(g > 0 and r == 0 and b == 0 for r, g, b in zone):
        return "green"
    if len(lit) == CI_LEDS and all(r > 0 and b > 0 and g == 0 for r, g, b in zone):
        return "purple"
    if len(lit) == 1 and lit[0][0] > lit[0][1] > 0 and lit[0][2] == 0:
        return "amber"
    return "other"


def milliamps(px):
    return sum(1 + (r + g + b) * 20 / 255 for r, g, b in px)


def checks(frames, requests, events, log):
    check("firmware booted and the web server came up on the emulated Ethernet port",
          any("ready at http://" in line for line in log), next((x for x in log if "ready at" in x), ""))
    want = [200, 401, 200, 200, 200, 200, 413, 200, 200]
    got = [e["status"] for e in events]
    check("each HTTP request got the expected status", got == want, f"got {got}")
    served = [r[3] for r in requests]
    check("the firmware logged the same statuses on its serial port", served == want, f"serial {served}")
    if len(requests) != len(want) or not frames:
        return {}
    end = frames[-1][0]

    def segment(i):
        lo = requests[i][0] + 100
        hi = requests[i + 1][0] if i + 1 < len(requests) else end + 1
        return [leds(f) for ms, f in frames if lo <= ms < hi]

    start = segment(0)
    dots = {next(k for k, c in enumerate(p[:STREAM_LEDS]) if c != (0, 0, 0)) for p in start if stream_class(p) == "dot"}
    check("no news yet: one dim white dot goes round, CI quarter dark",
          start and all(stream_class(p) == "dot" and ci_class(p) == "off" for p in start) and len(dots) >= 4,
          f"{len(start)} frames, dot seen at {len(dots)} positions")
    live = segment(2)
    reds = [p[0][0] for p in live]
    check("stream live: 12 LEDs red and breathing", live and all(stream_class(p) == "red" for p in live)
          and min(reds) < 0.8 * max(reds), f"red level {min(reds)} to {max(reds)}" if reds else "no frames")
    run = segment(3)
    spots = {next((k for k, c in enumerate(p[STREAM_LEDS:]) if c != (0, 0, 0)), -1) for p in run}
    check("CI running: one amber LED moving round the last quarter",
          run and all(ci_class(p) == "amber" and stream_class(p) == "red" for p in run) and len(spots) == CI_LEDS,
          f"{len(run)} frames, amber at {sorted(spots)}")
    fail = segment(4)
    kinds = {ci_class(p) for p in fail}
    check("CI failing: last quarter blinks purple", fail and kinds == {"purple", "off"}, f"seen {sorted(kinds)}")
    ok = segment(5)
    check("CI passing: last quarter green", ok and all(ci_class(p) == "green" for p in ok), f"{len(ok)} frames")
    off = segment(7) + segment(8)
    check("stream offline: first three quarters dark, CI still green",
          off and all(stream_class(p) == "off" and ci_class(p) == "green" for p in off), f"{len(off)} frames")
    seconds = (frames[-1][0] - frames[0][0]) / 1000
    fps = (len(frames) - 1) / seconds if seconds else 0
    check("frames printed at about 25 per second (every second frame of the 50 per second loop)",
          20 <= fps <= 26, f"{fps:.1f} per second over {seconds:.0f} s")
    worst = max(milliamps(leds(f)) for _, f in frames)
    check("every frame under the 450 mA limit", worst <= 450, f"highest estimate {worst:.0f} mA")
    return {"frames": len(frames), "seconds": round(seconds, 1), "frames_per_second": round(fps, 1),
            "highest_milliamps": round(worst), "requests": len(requests)}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--record", help="write the run to this JSON file for the replay page")
    args = ap.parse_args()
    if not ensure_deps():
        check("dependencies cloned at the pinned commits", False)
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        out = pathlib.Path(tmp)
        ran = subprocess.run(["docker", "run", "--rm", "--cpus=4", "-v", f"{ROOT}:/src:ro", "-v", f"{out}:/out",
                              "-v", "on-air-light-ccache:/root/.ccache", IMAGE, "bash", "-c",
                              INSIDE.replace("__TOKEN__", TOKEN)],
                             capture_output=True, timeout=3600)
        said = ran.stdout.decode("utf-8", "replace") + ran.stderr.decode("utf-8", "replace")
        for line in said.splitlines():
            if re.match(r"^\s*[\d.]+s |^(build|scenario) exit", line):
                print("     " + line.strip(), flush=True)
        built = "build exit 0" in said
        check("firmware builds for the esp32 target with LAMP_QEMU (ESP-IDF 6.1, Arduino-ESP32 4.0.0)", built,
              "" if built else (out / "build.log").read_text("utf-8", "replace")[-3000:] if (out / "build.log").exists() else said[-2000:])
        if not built:
            return 1
        read = lambda name: (out / name).read_text("utf-8", "replace").strip() if (out / name).exists() else ""
        frames, requests, log = parse_serial(read("serial.log"))
        events = json.loads(read("events.json") or '{"events": []}')
        numbers = checks(frames, requests, events.get("events", []), log)
        numbers["app_bytes"] = int(read("app-size.txt") or 0)
        numbers["ready_after_s"] = events.get("ready_after_s")
        print("     numbers:", json.dumps(numbers), flush=True)
        if args.record:
            rec = {
                "what": "A real run of the On-Air Light firmware (src/main.cpp built with LAMP_QEMU) on Espressif's QEMU, "
                        "machine esp32. Frames are the colors the firmware computed for the 16-LED ring and printed on its "
                        "serial port; requests are the web API calls tools/qemu_scenario.py sent over the emulated Ethernet port.",
                "recorded_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M UTC"),
                "emulator": read("qemu-version.txt"), "compiler": read("gcc-version.txt"),
                "esp_idf": "v6.1", "arduino_esp32": "4.0.0", "image": IMAGE,
                "numbers": numbers, "checks": [[n, g, d] for n, g, d in results],
                "boot_log": log, "requests": requests, "events": events.get("events", []), "frames": frames,
            }
            path = pathlib.Path(args.record)
            path.parent.mkdir(parents=True, exist_ok=True)
            text = json.dumps(rec, separators=(",", ":"))
            path.write_text(text, encoding="utf-8")
            # The same data as a script, so site/index.html also plays it when opened straight from disk
            # (browsers refuse fetch() on file:// pages).
            path.with_suffix(".js").write_text("window.QEMU_RUN = " + text + ";\n", encoding="utf-8")
            print(f"     recording written to {path} ({path.stat().st_size} bytes) and {path.with_suffix('.js')}", flush=True)
    passed = sum(1 for r in results if r[1])
    print(passed, "of", len(results))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
