// On-Air Light firmware (ESP32, Arduino core 3.x).
//
// - Serves the web API from lib/lamp_core/router.h on port 80 (also as on-air-light.local).
// - Polls GitHub Actions every 60 s when LAMP_GH_REPO is set.
// - Draws a frame on the LED ring 50 times a second.
//
// Wiring: LED ring data in to GPIO 16 (through a 330 ohm resistor), 5 V and GND from the
// board's USB 5 V pin. The current limit in RenderOptions keeps the ring under 450 mA.
//
// Built with LAMP_QEMU (the qemu/ build), the same firmware runs on Espressif's QEMU: the network
// comes up on the emulated Ethernet port instead of Wi-Fi, and frames and requests are also
// printed on the serial port. See src/qemu_board.h.
#include <Adafruit_NeoPixel.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "gh_runs.h"
#include "http_request.h"
#include "lamp_state.h"
#include "led_frame.h"
#include "qemu_board.h"
#include "router.h"
#include "secrets.h"

namespace {

constexpr uint8_t kLedPin = 16;
constexpr size_t kLedCount = 16;
constexpr uint32_t kFrameMs = 20;
constexpr uint32_t kGhPollMs = 60u * 1000u;
constexpr uint32_t kClientTimeoutMs = 2000;

Adafruit_NeoPixel ring(kLedCount, kLedPin, NEO_GRB + NEO_KHZ800);
WiFiServer server(80);
lamp::LampState state;
lamp::RenderOptions renderOptions;
lamp::Rgb frame[kLedCount];
uint32_t lastFrame = 0;
uint32_t lastGhPoll = 0;
bool ghPolledOnce = false;

// Sends the pixel buffer to the ring. Espressif's QEMU has no model of the RMT peripheral that
// clocks out the WS2812 data, and ring.show() never returns there (tested 2026-12-17: the
// firmware stopped at the first show() in setup()). In the QEMU build the frame goes to the
// serial port instead (qemu_board::reportFrame in loop()).
void showRing() {
#ifndef LAMP_QEMU
  ring.show();
#endif
}

void serveOneClient() {
  WiFiClient client = server.accept();
  if (!client) return;

  static lamp::HttpRequest req;  // static: 1.4 KB that should not live on the loop task's stack
  req.reset();
  lamp::HttpRequest::Status st = lamp::HttpRequest::Status::NeedMore;
  uint32_t start = millis();
  char buf[128];
  while (st == lamp::HttpRequest::Status::NeedMore && client.connected() && millis() - start < kClientTimeoutMs) {
    int n = client.read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
    if (n > 0) {
      st = req.feed(buf, static_cast<size_t>(n));
    } else {
      delay(1);
    }
  }

  lamp::Response res;
  if (st == lamp::HttpRequest::Status::Done) {
    lamp::route(req, state, millis(), LAMP_TOKEN, &res);
  } else {
    lamp::errorResponse(st == lamp::HttpRequest::Status::Error ? req.errorCode() : 400, &res);
  }

  char out[384];
  size_t len = lamp::formatResponse(res, out, sizeof(out));
  if (len > 0) client.write(reinterpret_cast<const uint8_t*>(out), len);
  client.stop();
#ifdef LAMP_QEMU
  qemu_board::reportRequest(req.method(), req.path(), res.code);
#endif
}

void pollGitHub() {
  if (sizeof(LAMP_GH_REPO) <= 1 || WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure tls;
  // Trust the Mozilla CA bundle that ships with the core (Arduino-ESP32 4.0, NetworkClientSecure
  // README). The first version called setCACertBundle(nullptr), which does not compile on that
  // core and, given a null bundle, detaches the bundle instead of loading it.
  // Compiled with PlatformIO on 2026-12-11; not run on a board yet.
  tls.useBuiltinCACertBundle();
  HTTPClient http;
  String url = String("https://api.github.com/repos/") + LAMP_GH_OWNER + "/" + LAMP_GH_REPO +
               "/actions/runs?per_page=1&exclude_pull_requests=true";
  if (!http.begin(tls, url)) return;
  http.setUserAgent("on-air-light");
  http.addHeader("Accept", "application/vnd.github+json");
  http.addHeader("X-GitHub-Api-Version", "2022-11-28");
  if (sizeof(LAMP_GH_TOKEN) > 1) http.addHeader("Authorization", String("Bearer ") + LAMP_GH_TOKEN);

  int code = http.GET();
  if (code == 200) {
    lamp::GhRunsScanner scanner;
    WiFiClient* body = http.getStreamPtr();
    char buf[256];
    uint32_t start = millis();
    while (scanner.result() == lamp::GhRunsScanner::Result::NeedMore && http.connected() && millis() - start < 10000) {
      int n = body->read(reinterpret_cast<uint8_t*>(buf), sizeof(buf));
      if (n > 0) {
        scanner.feed(buf, static_cast<size_t>(n));
      } else {
        delay(1);
      }
    }
    if (scanner.result() == lamp::GhRunsScanner::Result::Found) {
      state.setCi(scanner.toCi(), millis());
    }
    // On NoRuns or Error the CI value is left alone and goes stale after 10 minutes.
  }
  http.end();
}

}  // namespace

void setup() {
  Serial.begin(115200);
  ring.begin();
  ring.clear();
  showRing();
  renderOptions.maxMilliamps = 450;

#ifdef LAMP_QEMU
  Serial.printf("on-air-light (QEMU build): emulated Ethernet %s\n", qemu_board::networkBegin() ? "started" : "FAILED");
#else
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("on-air-light");
  WiFi.begin(LAMP_WIFI_SSID, LAMP_WIFI_PASSWORD);
#endif
  server.begin();
}

void loop() {
  static bool mdnsStarted = false;
#ifdef LAMP_QEMU
  if (qemu_board::networkUp() && !mdnsStarted) {
    mdnsStarted = MDNS.begin("on-air-light");
    if (mdnsStarted) MDNS.addService("http", "tcp", 80);
    Serial.printf("on-air-light ready at http://%s/status\n", qemu_board::localIp());
  }
#else
  if (WiFi.status() == WL_CONNECTED && !mdnsStarted) {
    mdnsStarted = MDNS.begin("on-air-light");
    if (mdnsStarted) MDNS.addService("http", "tcp", 80);
    Serial.printf("on-air-light ready at http://%s/status\n", WiFi.localIP().toString().c_str());
  }
#endif

  serveOneClient();

  uint32_t now = millis();
  if (!ghPolledOnce || now - lastGhPoll >= kGhPollMs) {
    ghPolledOnce = true;
    lastGhPoll = now;
    pollGitHub();
  }

  now = millis();
  if (now - lastFrame >= kFrameMs) {
    lastFrame = now;
    lamp::render(state.stream(now), state.ci(now), now, frame, kLedCount, renderOptions);
    for (size_t i = 0; i < kLedCount; ++i) ring.setPixelColor(i, frame[i].r, frame[i].g, frame[i].b);
    showRing();
#ifdef LAMP_QEMU
    qemu_board::reportFrame(now, frame, kLedCount);
#endif
  }
}
