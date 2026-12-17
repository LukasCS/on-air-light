"""Measures again every number the README gives for the QEMU run, and compares.

    python tools/prove.py

Runs tools/qemu_run.py (Docker, Espressif's ESP-IDF 6.1 image with QEMU) with --record into a temporary file and
compares the new run with the numbers stated in README.md (the CLAIMS below). Exact numbers must match exactly;
timing numbers must be within the stated range, because QEMU's speed depends on the PC it runs on.
Exit code 0 = every number holds.
"""
import json
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

# (key in the run's "numbers", what README.md says, test)
CLAIMS = [
    ("app_bytes", "QEMU firmware image is 505,008 bytes", lambda v: v == 505008),
    ("frames_per_second", "frames printed at 25 per second", lambda v: 24.0 <= v <= 26.0),
    ("highest_milliamps", "highest estimated ring current 387 mA, under the 450 mA limit", lambda v: 380 <= v <= 390),
    ("requests", "9 requests answered by the firmware", lambda v: v == 9),
    ("ready_after_s", "web server up a few seconds after QEMU starts (3.2 s on the recording PC)", lambda v: v is not None and v < 15),
]


def main():
    with tempfile.TemporaryDirectory() as tmp:
        rec_path = pathlib.Path(tmp) / "run.json"
        ran = subprocess.run([sys.executable, str(ROOT / "tools" / "qemu_run.py"), "--record", str(rec_path)],
                             capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=3600)
        print(ran.stdout[-2500:])
        if ran.returncode != 0 or not rec_path.exists():
            print("FAIL the QEMU run itself failed")
            print(ran.stderr[-2000:])
            return 1
        numbers = json.loads(rec_path.read_text(encoding="utf-8"))["numbers"]
    good = 0
    for key, said, test in CLAIMS:
        value = numbers.get(key)
        ok = test(value)
        good += ok
        print(("ok   " if ok else "FAIL ") + f"{said}: measured {value}")
    print(good, "of", len(CLAIMS))
    return 0 if good == len(CLAIMS) else 1


if __name__ == "__main__":
    sys.exit(main())
