// Host simulator: runs lamp_core behind a real TCP socket on a PC, so the web API, the
// GitHub scanner and the LED frames can be checked without an ESP32.
//
//   sim --port 8090 [--token secret] [--leds 16] [--gh-fixture runs.json]
//
// Extra endpoint, only in the simulator: GET /frame returns the current LED colors as
// {"leds":["ff0000",...],"milliamps":123}. With --gh-fixture the file is read and scanned
// every 2 s in 100-byte pieces, the way the firmware reads GitHub's answer.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <string>

#include "gh_runs.h"
#include "http_request.h"
#include "lamp_state.h"
#include "led_frame.h"
#include "router.h"

namespace {

uint32_t nowMs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint32_t>(static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1000000u);
}

void scanFixture(const char* path, lamp::LampState& state) {
  FILE* f = fopen(path, "rb");
  if (f == nullptr) return;
  lamp::GhRunsScanner scanner;
  char buf[100];
  size_t n;
  while (scanner.result() == lamp::GhRunsScanner::Result::NeedMore && (n = fread(buf, 1, sizeof(buf), f)) > 0) {
    scanner.feed(buf, n);
  }
  fclose(f);
  if (scanner.result() == lamp::GhRunsScanner::Result::Found) state.setCi(scanner.toCi(), nowMs());
}

}  // namespace

int main(int argc, char** argv) {
  int port = 8090;
  const char* token = "";
  size_t leds = 16;
  const char* fixture = nullptr;
  for (int i = 1; i + 1 < argc; i += 2) {
    if (strcmp(argv[i], "--port") == 0) port = atoi(argv[i + 1]);
    else if (strcmp(argv[i], "--token") == 0) token = argv[i + 1];
    else if (strcmp(argv[i], "--leds") == 0) leds = static_cast<size_t>(atoi(argv[i + 1]));
    else if (strcmp(argv[i], "--gh-fixture") == 0) fixture = argv[i + 1];
    else {
      fprintf(stderr, "unknown option %s\n", argv[i]);
      return 2;
    }
  }
  if (leds < lamp::kMinLeds || leds > lamp::kMaxLeds) {
    fprintf(stderr, "--leds must be %zu to %zu\n", lamp::kMinLeds, lamp::kMaxLeds);
    return 2;
  }
  signal(SIGPIPE, SIG_IGN);

  int listener = socket(AF_INET, SOCK_STREAM, 0);
  int yes = 1;
  setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(listener, 16) != 0) {
    perror("bind/listen");
    return 1;
  }
  printf("simulator listening on http://127.0.0.1:%d (%zu LEDs, token %s)\n", port, leds, token[0] ? "on" : "off");
  fflush(stdout);

  lamp::LampState state;
  lamp::RenderOptions opt;
  opt.maxMilliamps = 450;
  lamp::Rgb frame[lamp::kMaxLeds];
  uint32_t lastScan = 0;
  bool scanned = false;

  while (true) {
    if (fixture != nullptr && (!scanned || nowMs() - lastScan >= 2000)) {
      scanFixture(fixture, state);
      scanned = true;
      lastScan = nowMs();
    }

    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(listener, &fds);
    timeval tv{0, 200000};
    if (select(listener + 1, &fds, nullptr, nullptr, &tv) <= 0) continue;
    int client = accept(listener, nullptr, nullptr);
    if (client < 0) continue;
    timeval rcv{2, 0};
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &rcv, sizeof(rcv));

    lamp::HttpRequest req;
    lamp::HttpRequest::Status st = lamp::HttpRequest::Status::NeedMore;
    char buf[128];
    while (st == lamp::HttpRequest::Status::NeedMore) {
      ssize_t n = recv(client, buf, sizeof(buf), 0);
      if (n <= 0) break;
      st = req.feed(buf, static_cast<size_t>(n));
    }

    lamp::Response res;
    uint32_t now = nowMs();
    std::string extra;
    if (st == lamp::HttpRequest::Status::Done && strcmp(req.path(), "/frame") == 0 && strcmp(req.method(), "GET") == 0) {
      lamp::render(state.stream(now), state.ci(now), now, frame, leds, opt);
      extra = "{\"leds\":[";
      for (size_t i = 0; i < leds; ++i) {
        char hex[12];
        snprintf(hex, sizeof(hex), "%s\"%02x%02x%02x\"", i ? "," : "", frame[i].r, frame[i].g, frame[i].b);
        extra += hex;
      }
      extra += "],\"milliamps\":" + std::to_string(lamp::estimateMilliamps(frame, leds, opt)) + "}";
    } else if (st == lamp::HttpRequest::Status::Done) {
      lamp::route(req, state, now, token, &res);
    } else {
      lamp::errorResponse(st == lamp::HttpRequest::Status::Error ? req.errorCode() : 400, &res);
    }

    std::string out;
    if (!extra.empty()) {
      out = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(extra.size()) +
            "\r\nConnection: close\r\n\r\n" + extra;
    } else {
      char raw[384];
      size_t len = lamp::formatResponse(res, raw, sizeof(raw));
      out.assign(raw, len);
    }
    send(client, out.data(), out.size(), 0);
    close(client);
  }
}
