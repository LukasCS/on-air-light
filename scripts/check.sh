#!/usr/bin/env bash
# Checks the On-Air Light logic on a PC. No ESP32 or LED ring is used.
# Steps: cppcheck, host tests with AddressSanitizer and UndefinedBehaviorSanitizer, then the
# simulator (the same lamp_core code behind a real socket) driven with curl and tools/lamp.py.
set -euo pipefail
cd "$(dirname "$0")/.."
PORT="${PORT:-8090}"
CXX="${CXX:-g++}"
FLAGS=(-std=c++17 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror -Ilib/lamp_core/src)
step() { printf '\n== %s\n' "$*"; }
mkdir -p build

step "cppcheck"
cppcheck --std=c++17 --enable=warning,style,performance,portability --inline-suppr --error-exitcode=1 --quiet \
  -Ilib/lamp_core/src lib/lamp_core/src host test/host
echo "cppcheck ok"

step "host tests (ASan + UBSan)"
"$CXX" "${FLAGS[@]}" -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
  -DFIXTURE_DIR="\"$PWD/test/fixtures\"" test/host/test_main.cpp lib/lamp_core/src/*.cpp -o build/tests
./build/tests

step "object sizes (x86-64 host)"
"$CXX" "${FLAGS[@]}" -O2 host/sizes.cpp lib/lamp_core/src/*.cpp -o build/sizes
./build/sizes

step "simulator on port $PORT"
"$CXX" "${FLAGS[@]}" -O2 host/sim.cpp lib/lamp_core/src/*.cpp -o build/sim
tmp=$(mktemp -d)
cp test/fixtures/runs-in-progress.json "$tmp/runs.json"
./build/sim --port "$PORT" --token "t0ken" --leds 16 --gh-fixture "$tmp/runs.json" >"$tmp/sim.log" 2>&1 &
sim=$!
trap 'kill $sim 2>/dev/null || true; rm -rf "$tmp"' EXIT
for _ in $(seq 1 50); do grep -q listening "$tmp/sim.log" && break; sleep 0.1; done
URL="http://127.0.0.1:$PORT"
pass=0
ok() { pass=$((pass + 1)); echo "ok   $*"; }
fail() { echo "FAIL: $*"; exit 1; }
code() { curl -s -o /dev/null -w '%{http_code}' "$@"; }
json() { python3 -I -c "import json,sys; d=json.load(sys.stdin); print($1)"; }

[[ $(curl -s "$URL/status" | json 'd["stream"], d["ci"]') == "unknown running" ]] && ok "starts unknown; CI running from the GitHub fixture" || fail "start state"
[[ $(code -X POST "$URL/stream" -d '{"state":"live"}') == 401 ]] && ok "POST without token -> 401" || fail "no token"
[[ $(code -X POST -H 'X-Lamp-Token: wrong' "$URL/stream" -d '{"state":"live"}') == 401 ]] && ok "wrong token -> 401" || fail "wrong token"
python3 -I tools/lamp.py --url "$URL" --token t0ken stream live >/dev/null && ok "lamp.py stream live" || fail "lamp.py stream"
[[ $(curl -s "$URL/status" | json 'd["stream"]') == live ]] && ok "status shows live" || fail "live"
frame=$(curl -s "$URL/frame")
[[ $(echo "$frame" | json 'sum(1 for c in d["leds"][:12] if c[2:]=="0000" and int(c[:2],16)>=178)') == 12 ]] \
  && ok "frame: 12 stream LEDs are red" || fail "red frame $frame"
[[ $(echo "$frame" | json 'sum(1 for c in d["leds"][12:] if c=="ff7800")') == 1 ]] \
  && ok "frame: one amber CI LED (running)" || fail "amber frame $frame"
[[ $(echo "$frame" | json 'd["milliamps"] <= 450') == True ]] && ok "frame under 450 mA" || fail "current"

cp test/fixtures/runs-failure.json "$tmp/runs.json"
sleep 2.3
[[ $(curl -s "$URL/status" | json 'd["ci"]') == failing ]] && ok "new GitHub answer -> CI failing" || fail "ci failing"
rm "$tmp/runs.json"  # stop the simulator's GitHub reads so they do not overwrite the next CI value
LAMP_TOKEN=t0ken python3 -I tools/lamp.py --url "$URL" ci passing >/dev/null && ok "lamp.py ci passing (token from env)" || fail "ci passing"
[[ $(curl -s "$URL/frame" | json 'd["leds"][12:]') == "['00c800', '00c800', '00c800', '00c800']" ]] && ok "frame: CI LEDs green" || fail "green"
set +e; python3 -I tools/lamp.py --url "$URL" --token t0ken stream maybe 2>/dev/null; rc=$?; set -e
[[ $rc == 1 ]] && ok "lamp.py bad state -> exit 1" || fail "bad state rc $rc"
set +e; python3 -I tools/lamp.py --url "http://127.0.0.1:1" status 2>/dev/null; rc=$?; set -e
[[ $rc == 2 ]] && ok "lamp.py unreachable lamp -> exit 2" || fail "unreachable rc $rc"
[[ $(code -X POST -H 'X-Lamp-Token: t0ken' -H 'Transfer-Encoding: chunked' "$URL/ci" -d '{"state":"failing"}') == 411 ]] && ok "chunked body -> 411" || fail "chunked"
[[ $(code -X POST -H 'X-Lamp-Token: t0ken' "$URL/ci" --data-binary "$(head -c 300 /dev/zero | tr '\0' x)") == 413 ]] && ok "300-byte body -> 413" || fail "413"
[[ $(code -H "X-Pad: $(head -c 1100 /dev/zero | tr '\0' p)" "$URL/status") == 431 ]] && ok "1100-byte header -> 431" || fail "431"
[[ $(code "$URL/nothing") == 404 ]] && ok "unknown path -> 404" || fail "404"
python3 -I tools/lamp.py --url "$URL" --token t0ken stream offline >/dev/null
[[ $(curl -s "$URL/frame" | json 'all(c=="000000" for c in d["leds"][:12])') == True ]] && ok "offline: stream LEDs dark" || fail "offline"
kill -0 $sim && ok "simulator still running after all requests" || fail "simulator died"
echo "simulator checks: $pass ok"

echo
echo "CHECK PASSED"
