"""Runs inside the ESP-IDF container next to QEMU. Sends the scenario's HTTP requests to the firmware
through QEMU's forwarded port and writes what each request got back. Python standard library only.

    python3 -I qemu_scenario.py <serial log> <events json out> [port]
"""
import json
import sys
import time
import urllib.error
import urllib.request

TOKEN = "qemu-demo-token"


def call(port, method, path, body=None, token=None, raw_body=None):
    data = raw_body if raw_body is not None else (None if body is None else json.dumps(body).encode())
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=data, method=method)
    if data is not None:
        req.add_header("Content-Type", "application/json")
    if token:
        req.add_header("X-Lamp-Token", token)
    try:
        with urllib.request.urlopen(req, timeout=10) as resp:
            return resp.status, resp.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as err:
        return err.code, err.read().decode("utf-8", "replace")
    except OSError as err:
        return 0, str(err)


# (seconds to wait after the previous step, label, method, path, json body, token, raw body)
STEPS = [
    (0.0, "status at start", "GET", "/status", None, None, None),
    (6.0, "stream live without the token", "POST", "/stream", {"state": "live"}, None, None),
    (0.5, "stream live", "POST", "/stream", {"state": "live"}, TOKEN, None),
    (6.0, "CI running", "POST", "/ci", {"state": "running"}, TOKEN, None),
    (5.0, "CI failing", "POST", "/ci", {"state": "failing"}, TOKEN, None),
    (5.0, "CI passing", "POST", "/ci", {"state": "passing"}, TOKEN, None),
    (5.0, "body over 256 bytes", "POST", "/ci", None, TOKEN, b'{"state":"' + b"x" * 300 + b'"}'),
    (0.5, "stream offline", "POST", "/stream", {"state": "offline"}, TOKEN, None),
    (5.0, "status at the end", "GET", "/status", None, None, None),
]


def main():
    serial, out = sys.argv[1], sys.argv[2]
    port = int(sys.argv[3]) if len(sys.argv) > 3 else 18080
    start = time.time()
    while time.time() - start < 120:
        try:
            with open(serial, encoding="utf-8", errors="replace") as f:
                if "ready at http://" in f.read():
                    break
        except FileNotFoundError:
            pass
        time.sleep(0.2)
    else:
        json.dump({"ready": False, "events": []}, open(out, "w"))
        return 1
    ready_s = time.time() - start
    events = []
    for wait, label, method, path, body, token, raw in STEPS:
        time.sleep(wait)
        t = time.time() - start
        code, text = call(port, method, path, body, token, raw)
        events.append({"t": round(t, 3), "label": label, "method": method, "path": path, "status": code, "body": text})
        print(f"{t:6.2f}s {method} {path} -> {code} {text}", flush=True)
    time.sleep(1.0)
    with open(out, "w", encoding="utf-8") as f:
        json.dump({"ready": True, "ready_after_s": round(ready_s, 2), "events": events}, f, indent=1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
