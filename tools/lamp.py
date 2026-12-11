#!/usr/bin/env python3
"""Send stream or CI status to an On-Air Light from a PC, a script or a CI job.

  lamp.py [--url http://on-air-light.local] [--token T] stream live|offline
  lamp.py [--url ...] [--token T] ci running|passing|failing|unknown
  lamp.py [--url ...] status
  lamp.py [--url ...] [--token T] heartbeat live --every 30   (repeats until stopped)

The token can also come from the LAMP_TOKEN environment variable. Exit code 0 on success,
1 when the lamp answered with an error, 2 when it could not be reached.
"""
import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.request


def call(url, path, token=None, body=None):
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(url.rstrip("/") + path, data=data, method="POST" if body is not None else "GET")
    if body is not None:
        req.add_header("Content-Type", "application/json")
    if token:
        req.add_header("X-Lamp-Token", token)
    try:
        with urllib.request.urlopen(req, timeout=5) as resp:
            return resp.status, json.loads(resp.read() or b"{}")
    except urllib.error.HTTPError as err:
        return err.code, json.loads(err.read() or b"{}")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--url", default=os.environ.get("LAMP_URL", "http://on-air-light.local"))
    p.add_argument("--token", default=os.environ.get("LAMP_TOKEN", ""))
    p.add_argument("--every", type=float, default=30.0, help="seconds between heartbeats")
    p.add_argument("command", choices=["stream", "ci", "status", "heartbeat"])
    p.add_argument("state", nargs="?")
    a = p.parse_args()

    try:
        if a.command == "status":
            code, body = call(a.url, "/status")
            print(json.dumps(body))
            return 0 if code == 200 else 1
        if a.state is None:
            p.error(f"{a.command} needs a state")
        path = "/ci" if a.command == "ci" else "/stream"
        while True:
            code, body = call(a.url, path, a.token, {"state": a.state})
            if code != 200:
                print(f"lamp answered {code}: {body.get('error', body)}", file=sys.stderr)
                return 1
            if a.command != "heartbeat":
                print(f"{a.command} = {a.state}")
                return 0
            time.sleep(a.every)
    except (urllib.error.URLError, OSError) as err:
        print(f"cannot reach {a.url}: {err}", file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
