"""Runs everything that can run without a board, on this machine.

    python tools/see_it_run.py

1. In Docker (debian:bookworm with g++, cppcheck, curl and python3, limited to 4 CPUs) on a copy of the project:
   scripts/check.sh (cppcheck, the host checks with the sanitizers, the fuzzing, the simulator checks).
2. In Docker (python:3.13 with PlatformIO): `pio run` for the esp32dev board with src/secrets.example.h as
   src/secrets.h. This compiles src/main.cpp against the Arduino-ESP32 core and the NeoPixel library, which the
   first build could not do, and prints how much flash and RAM the firmware takes.

Flashing a board and watching the LEDs needs the hardware, so it is not done here. Exit code 1 when a check fails.
"""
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


def main():
    host_checks()
    firmware()
    print(sum(results), "of", len(results))
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
