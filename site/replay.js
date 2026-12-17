// Plays back site/recording/qemu-run.json: the LED frames and web requests that the firmware printed
// on its serial port while it ran on Espressif's QEMU. Nothing here simulates the lamp; every color
// drawn is a frame the firmware computed during that run.
(function () {
  "use strict";
  const LEDS = 16;
  const RADIUS = 92;
  const STATE_AFTER = {
    "stream live": ["live", null],
    "CI running": [null, "running"],
    "CI failing": [null, "failing"],
    "CI passing": [null, "passing"],
    "stream offline": ["offline", null],
  };

  const $ = (id) => document.getElementById(id);
  const svgNS = "http://www.w3.org/2000/svg";
  const ring = $("ring");
  const dots = [];
  let rec = null;
  let t0 = 0, t1 = 1;           // firmware millis of the first and last frame
  let now = 0;                   // current firmware millis
  let playing = true, speed = 1, lastWall = null;

  function buildRing() {
    const base = document.createElementNS(svgNS, "circle");
    base.setAttribute("r", RADIUS);
    base.setAttribute("fill", "none");
    base.setAttribute("stroke", "#2a2e36");
    base.setAttribute("stroke-width", "26");
    ring.appendChild(base);
    for (let i = 0; i < LEDS; i++) {
      const a = (i / LEDS) * Math.PI * 2 - Math.PI / 2;
      const glow = document.createElementNS(svgNS, "circle");
      glow.setAttribute("cx", (Math.cos(a) * RADIUS).toFixed(2));
      glow.setAttribute("cy", (Math.sin(a) * RADIUS).toFixed(2));
      glow.setAttribute("r", "17");
      glow.setAttribute("opacity", "0.35");
      const led = document.createElementNS(svgNS, "circle");
      led.setAttribute("cx", glow.getAttribute("cx"));
      led.setAttribute("cy", glow.getAttribute("cy"));
      led.setAttribute("r", "9");
      led.setAttribute("stroke", "#444a55");
      led.setAttribute("stroke-width", "1.5");
      ring.appendChild(glow);
      ring.appendChild(led);
      dots.push([glow, led]);
    }
    const label = document.createElementNS(svgNS, "text");
    label.setAttribute("text-anchor", "middle");
    label.setAttribute("y", "6");
    label.setAttribute("fill", "#a3a9b4");
    label.setAttribute("font-size", "10");
    label.textContent = "16 LEDs, LED 0 at the top";
    ring.appendChild(label);
  }

  // Shows a channel value 0..255 brighter on screen, the way a lit LED looks next to an unlit one.
  function screenColor(hex) {
    const v = [0, 2, 4].map((k) => parseInt(hex.substr(k, 2), 16));
    if (v[0] + v[1] + v[2] === 0) return "#111317";
    const peak = Math.max(...v);
    const gain = Math.min(255 / peak, 1 + 6 * (1 - peak / 255));
    return "rgb(" + v.map((c) => Math.round(Math.min(255, c * gain))).join(",") + ")";
  }

  function frameAt(ms) {
    const f = rec.frames;
    let lo = 0, hi = f.length - 1;
    if (ms <= f[0][0]) return f[0];
    while (lo < hi) {
      const mid = (lo + hi + 1) >> 1;
      if (f[mid][0] <= ms) lo = mid; else hi = mid - 1;
    }
    return f[lo];
  }

  function drawFrame(frame) {
    const hex = frame[1];
    for (let i = 0; i < LEDS; i++) {
      const c = hex.substr(i * 6, 6);
      const col = screenColor(c);
      dots[i][0].setAttribute("fill", c === "000000" ? "none" : col);
      dots[i][1].setAttribute("fill", col);
    }
  }

  function render() {
    drawFrame(frameAt(now));
    $("clock").textContent = ((now - t0) / 1000).toFixed(1) + " s of " + ((t1 - t0) / 1000).toFixed(1) + " s";
    $("scrub").value = Math.round(((now - t0) / (t1 - t0)) * 1000);

    // Requests and the state they set, as the firmware reported them (R lines on the serial port).
    let stream = "unknown", ci = "unknown";
    const items = $("requests").children;
    const lines = rec.boot_log.slice();
    rec.requests.forEach((r, i) => {
      const done = r[0] <= now;
      items[i].className = done ? (i + 1 < rec.requests.length && rec.requests[i + 1][0] <= now ? "done" : "now") : "";
      if (!done) return;
      lines.push("R " + r[0] + " " + r[1] + " " + r[2] + " " + r[3]);
      const ev = rec.events[i];
      const change = ev && ev.status === 200 ? STATE_AFTER[ev.label] : null;
      if (change) { stream = change[0] || stream; ci = change[1] || ci; }
    });
    $("state").textContent = "stream: " + stream + "   CI: " + ci;
    const text = lines.join("\n");
    const pre = $("serial");
    if (pre.textContent !== text) { pre.textContent = text; pre.scrollTop = pre.scrollHeight; }
  }

  function tick(wall) {
    if (playing && lastWall !== null) {
      now += (wall - lastWall) * speed;
      if (now >= t1) { now = t1; playing = false; $("play").textContent = "Play"; }
    }
    lastWall = wall;
    render();
    requestAnimationFrame(tick);
  }

  function start(data) {
    rec = data;
    t0 = rec.frames[0][0];
    t1 = rec.frames[rec.frames.length - 1][0];
    now = t0;
    const day = rec.recorded_utc.slice(0, 10);
    $("banner").textContent = "Recording of a real run, " + day + " (" + rec.recorded_utc + "): the firmware ran on " +
      "Espressif's QEMU, an emulated ESP32. Not live: this page plays back what the firmware printed during that run.";
    const list = $("requests");
    const marks = $("marks");
    rec.requests.forEach((r, i) => {
      const ev = rec.events[i] || { label: "" };
      const li = document.createElement("li");
      li.innerHTML = "<code></code> ";
      li.firstChild.textContent = r[1] + " " + r[2] + " \u2192 " + r[3];
      li.appendChild(document.createTextNode(ev.label + " (at " + ((r[0] - t0) / 1000).toFixed(1) + " s)"));
      list.appendChild(li);
      const m = document.createElement("span");
      m.style.left = (((r[0] - t0) / (t1 - t0)) * 100).toFixed(2) + "%";
      m.title = ev.label;
      marks.appendChild(m);
    });
    const checks = $("checks");
    rec.checks.forEach((c) => {
      const li = document.createElement("li");
      li.textContent = c[0] + (c[2] ? " (" + c[2] + ")" : "");
      if (!c[1]) li.className = "fail";
      checks.appendChild(li);
    });
    const n = rec.numbers;
    $("versions").textContent = n.frames + " frames over " + n.seconds + " s (" + n.frames_per_second +
      " frames per second); highest estimated ring current " + n.highest_milliamps + " mA. Emulator: " + rec.emulator +
      ". Compiler: " + rec.compiler + ". ESP-IDF " + rec.esp_idf + ", Arduino-ESP32 " + rec.arduino_esp32 + ".";
    requestAnimationFrame(tick);
  }

  buildRing();
  $("play").addEventListener("click", () => {
    if (!rec) return;
    if (!playing && now >= t1) now = t0;
    playing = !playing;
    $("play").textContent = playing ? "Pause" : "Play";
  });
  $("speed").addEventListener("click", () => {
    speed = speed === 1 ? 2 : speed === 2 ? 4 : 1;
    $("speed").textContent = "Speed " + speed + "x";
  });
  $("restart").addEventListener("click", () => { now = t0; playing = true; $("play").textContent = "Pause"; });
  $("scrub").addEventListener("input", (e) => {
    if (!rec) return;
    now = t0 + (Number(e.target.value) / 1000) * (t1 - t0);
  });

  const params = new URLSearchParams(location.search);
  const load = window.QEMU_RUN ? Promise.resolve(window.QEMU_RUN)
    : fetch("recording/qemu-run.json").then((r) => { if (!r.ok) throw new Error("HTTP " + r.status); return r.json(); });
  load
    .then((data) => {
      start(data);
      const at = Number(params.get("t"));          // ?t=12.5 opens the page paused at 12.5 s
      if (params.has("t") && Number.isFinite(at)) { now = Math.min(t1, t0 + at * 1000); playing = false; $("play").textContent = "Play"; }
    })
    .catch((err) => { $("banner").textContent = "Could not load recording/qemu-run.json: " + err.message; });
})();
