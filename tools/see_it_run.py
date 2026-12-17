"""Runs everything that can run without a board, on this machine.

    python tools/see_it_run.py              all four steps
    python tools/see_it_run.py --skip-pio   leave out step 2 (for a network that blocks PlatformIO's registry)

1. In Docker (debian:bookworm with g++, cppcheck, curl and python3, limited to 4 CPUs) on a copy of the project:
   scripts/check.sh (cppcheck, the host checks with the sanitizers, the fuzzing, the simulator checks).
2. In Docker (python:3.13 with PlatformIO): `pio run` for the esp32dev board with src/secrets.example.h as
   src/secrets.h. This compiles src/main.cpp against the Arduino-ESP32 core and the NeoPixel library, which the
   first build could not do, and prints how much flash and RAM the firmware takes.
3. tools/qemu_run.py: builds the firmware with LAMP_QEMU in Espressif's ESP-IDF 6.1 image, boots it on
   Espressif's QEMU (emulated ESP32), drives the web API over the emulated Ethernet port and checks every LED
   state the firmware prints on its serial port (12 checks).
4. The board build of the same firmware (no LAMP_QEMU: Wi-Fi, mDNS and the RMT LED driver) with ESP-IDF 6.1 and
   Arduino-ESP32 4.0.0 as a component, in the same image. This is the code a real board runs; it is compiled,
   not run.

(Steps 1 and 2 were steps 1 and 2 before round 4; 3 and 4 are new.) Flashing a board and watching real LEDs needs
the hardware, so it is not done here. Exit code 0 = every step passed; each step prints its checks.
"""
import argparse
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
COPY = "mkdir /w && cd /src && tar --exclude=./.pio -cf - . | tar --no-same-owner -xf - -C /w && cd /w"
results = []


def check(name, good, detail=""):
    results.append(bool(good))
    print(("ok   " if good else "FAIL ") + name, detail, flush=True)


def run(image, script, volumes=(), timeout=2400):
    args = ["docker", "run", "--rm", "--cpus=4", "-v", f"{ROOT}:/src:ro"]
    for v in volumes:
        args += ["-v", v]
    ran = subprocess.run(args + [image, "bash", "-c", script], capture_output=True, timeout=timeout)
    return re.sub(r"\x1b\[[0-9;]*m", "", ran.stdout.decode("utf-8", "replace") + ran.stderr.decode("utf-8", "replace"))


def host_checks():
    said = run("debian:bookworm", "apt-get update -qq >/dev/null && apt-get install -y -qq g++ cppcheck curl python3 make >/dev/null 2>&1; "
               + COPY + " && g++ --version | head -1 && bash scripts/check.sh 2>&1; echo \"check exit $?\"")
    print("     " + (re.search(r"g\+\+ .*", said) or re.search(r"$", said)).group(0))
    for line in re.findall(r".*(?:checks? (?:passed|ok)|passed|fuzz|no crash|simulator).*", said, re.I)[-8:]:
        print("     " + " ".join(line.split())[:200])
    check("scripts/check.sh passes: cppcheck, host checks with sanitizers, fuzzing, simulator", "check exit 0" in said,
          "" if "check exit 0" in said else said[-2500:])


def firmware():
    said = run("python:3.13-bookworm", "pip install -q platformio 2>&1 | tail -1; pio --version; " + COPY
               + " && cp src/secrets.example.h src/secrets.h && pio run -e esp32dev 2>&1 | tail -40; echo \"pio exit ${PIPESTATUS[0]}\"",
               volumes=["on-air-light-pio:/root/.platformio"])
    for line in re.findall(r"^(?:PlatformIO Core, version|RAM|Flash|PLATFORM|PACKAGES|Dependency Graph|\|--).*$", said, re.M):
        print("     " + line.strip()[:200])
    warnings = re.findall(r"^src/main\.cpp:\d+:\d+: warning: .*$", said, re.M)
    for w in warnings[:10]:
        print("     " + w[:200])
    check("src/main.cpp compiles for the ESP32 (pio run, esp32dev, Arduino core)", "pio exit 0" in said and "SUCCESS" in said,
          f"{len(warnings)} warnings in main.cpp" if "SUCCESS" in said else said[-3000:])


def qemu():
    ran = subprocess.run([sys.executable, str(ROOT / "tools" / "qemu_run.py")], capture_output=True, timeout=3600,
                         encoding="utf-8", errors="replace")
    for line in ran.stdout.splitlines():
        if line.startswith(("ok", "FAIL", "     numbers")):
            print("     " + line[:220])
    check("firmware runs on Espressif's QEMU and every LED state checks out (tools/qemu_run.py)", ran.returncode == 0,
          "" if ran.returncode == 0 else (ran.stdout + ran.stderr)[-3000:])


BOARD = r"""
mkdir /w && cd /src && tar --exclude=./.pio --exclude=./qemu/build --exclude=./build -cf - . | tar --no-same-owner -xf - -C /w && cd /w
cp src/secrets.example.h src/secrets.h
. /opt/esp/idf/export.sh >/dev/null 2>&1
export IDF_COMPONENT_MANAGER=0
cd qemu && idf.py -B build-board -DLAMP_BOARD=1 set-target esp32 > /tmp/b.log 2>&1 && idf.py -B build-board -DLAMP_BOARD=1 build >> /tmp/b.log 2>&1
echo "board build exit $?"
grep -E "main\.cpp.*(warning|error)" /tmp/b.log | head -10
echo "LAMP_QEMU in compile commands: $(grep -c LAMP_QEMU build-board/compile_commands.json)"
stat -c "board app bytes %s" build-board/on_air_light_qemu.bin
"""


def board_idf():
    sys.path.insert(0, str(ROOT / "tools"))
    import qemu_run
    if not qemu_run.ensure_deps():
        check("board build of src/main.cpp with ESP-IDF 6.1 (Wi-Fi, mDNS, RMT LEDs)", False, "could not get qemu/deps")
        return
    said = run(qemu_run.IMAGE, BOARD, volumes=["on-air-light-ccache:/root/.ccache"])
    for line in re.findall(r"^(?:board build exit|LAMP_QEMU in|board app bytes|.*main\.cpp.*warning).*$", said, re.M):
        print("     " + line[:200])
    good = "board build exit 0" in said and "LAMP_QEMU in compile commands: 0" in said
    check("board build of src/main.cpp with ESP-IDF 6.1 and Arduino-ESP32 4.0.0 (Wi-Fi, mDNS, RMT LEDs)", good,
          "" if good else said[-3000:])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--skip-pio", action="store_true", help="leave out the PlatformIO build (step 2)")
    args = ap.parse_args()
    host_checks()
    if not args.skip_pio:
        firmware()
    else:
        print("skip src/main.cpp with PlatformIO (--skip-pio)", flush=True)
    qemu()
    board_idf()
    print(sum(results), "of", len(results))
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
