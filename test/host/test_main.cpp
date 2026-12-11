// Host tests for lamp_core. Build and run with scripts/check.sh (g++ with AddressSanitizer
// and UndefinedBehaviorSanitizer). No test library is needed.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "gh_runs.h"
#include "http_request.h"
#include "lamp_state.h"
#include "led_frame.h"
#include "router.h"

using namespace lamp;

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                                     \
  do {                                                                  \
    ++g_checks;                                                         \
    if (!(cond)) {                                                      \
      ++g_failures;                                                     \
      fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    }                                                                   \
  } while (0)
#define CHECK_STR(a, b) CHECK(strcmp((a), (b)) == 0)

static std::string fixture(const char* name) {
  std::ifstream f(std::string(FIXTURE_DIR) + "/" + name, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

static bool same(Rgb a, Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

// ---------------------------------------------------------------- state
static void testState() {
  LampState s;
  CHECK(s.stream(0) == Stream::Unknown);
  CHECK(s.ci(0) == Ci::Unknown);
  CHECK(s.streamAgeMs(5) == UINT32_MAX);

  s.setStream(Stream::Live, 1000);
  CHECK(s.stream(1000 + kStreamStaleMs) == Stream::Live);
  CHECK(s.stream(1000 + kStreamStaleMs + 1) == Stream::Unknown);
  CHECK(s.liveForMs(31000) == 30000);
  s.setStream(Stream::Live, 31000);  // heartbeat: live-since stays at the first report
  CHECK(s.liveForMs(61000) == 60000);
  s.setStream(Stream::Offline, 62000);
  CHECK(s.liveForMs(62000) == 0);

  // millis() wraps after 2^32 ms; ages must still be right across the wrap.
  LampState w;
  uint32_t before = 0xFFFFFF00u;
  w.setStream(Stream::Live, before);
  w.setCi(Ci::Failing, before);
  uint32_t after = before + 5000u;  // wraps to a small number
  CHECK(after < before);
  CHECK(w.stream(after) == Stream::Live);
  CHECK(w.streamAgeMs(after) == 5000);
  CHECK(w.liveForMs(after) == 5000);
  CHECK(w.ci(before + kCiStaleMs) == Ci::Failing);
  CHECK(w.ci(before + kCiStaleMs + 1) == Ci::Unknown);

  Stream st;
  Ci c;
  CHECK(parseStream("live", &st) && st == Stream::Live);
  CHECK(!parseStream("LIVE", &st));
  CHECK(parseCi("failing", &c) && c == Ci::Failing);
  CHECK(!parseCi("broken", &c));
  CHECK_STR(toString(Ci::Running), "running");
}

// ---------------------------------------------------------------- LED frames
static void testRender() {
  RenderOptions big;
  big.maxMilliamps = 10000;  // no current limit in effect
  Rgb f[16];

  CHECK(render(Stream::Live, Ci::Passing, 0, f, 16, big));
  CHECK(ciZoneStart(16) == 12);
  for (int i = 0; i < 12; ++i) CHECK(f[i].r >= 178 && f[i].g == 0 && f[i].b == 0);
  for (int i = 12; i < 16; ++i) CHECK(same(f[i], Rgb{0, 200, 0}));

  // Breathing stays between 70% and 100% of full red.
  int lo = 255, hi = 0;
  for (uint32_t t = 0; t < 3000; t += 10) {
    render(Stream::Live, Ci::Unknown, t, f, 16, big);
    lo = f[0].r < lo ? f[0].r : lo;
    hi = f[0].r > hi ? f[0].r : hi;
  }
  CHECK(lo == 178);
  CHECK(hi == 255);

  render(Stream::Offline, Ci::Failing, 100, f, 16, big);
  for (int i = 0; i < 12; ++i) CHECK(same(f[i], Rgb{0, 0, 0}));
  for (int i = 12; i < 16; ++i) CHECK(same(f[i], Rgb{170, 0, 255}));
  render(Stream::Offline, Ci::Failing, 600, f, 16, big);
  for (int i = 12; i < 16; ++i) CHECK(same(f[i], Rgb{0, 0, 0}));

  // Running: exactly one amber LED in the CI zone, moving every 150 ms.
  int lastLit = -1;
  for (uint32_t t = 0; t < 600; t += 150) {
    render(Stream::Offline, Ci::Running, t, f, 16, big);
    int lit = -1, count = 0;
    for (int i = 12; i < 16; ++i) {
      if (!same(f[i], Rgb{0, 0, 0})) {
        lit = i;
        ++count;
        CHECK(same(f[i], Rgb{255, 120, 0}));
      }
    }
    CHECK(count == 1);
    CHECK(lit != lastLit);
    lastLit = lit;
  }

  // Unknown stream: one dim dot in the stream zone.
  render(Stream::Unknown, Ci::Unknown, 1234, f, 16, big);
  int dots = 0;
  for (int i = 0; i < 16; ++i) dots += !same(f[i], Rgb{0, 0, 0});
  CHECK(dots == 1);

  RenderOptions dim = big;
  dim.maxBrightness = 128;
  render(Stream::Offline, Ci::Passing, 0, f, 16, dim);
  CHECK(same(f[12], Rgb{0, 100, 0}));

  CHECK(!render(Stream::Live, Ci::Passing, 0, f, 3, big));
  Rgb many[kMaxLeds + 1];
  CHECK(!render(Stream::Live, Ci::Passing, 0, many, kMaxLeds + 1, big));

  // The current limit holds for every state, ring size, budget and time step tried.
  const Stream streams[] = {Stream::Unknown, Stream::Offline, Stream::Live};
  const Ci cis[] = {Ci::Unknown, Ci::Running, Ci::Passing, Ci::Failing};
  const uint16_t budgets[] = {0, 20, 60, 100, 250, 450, 500, 900, 2000};
  Rgb frame[kMaxLeds];
  long frames = 0;
  bool allUnder = true;
  bool limitedLiveIsStillRed = true;
  for (size_t n = kMinLeds; n <= kMaxLeds; ++n) {
    for (uint16_t budget : budgets) {
      RenderOptions opt;
      opt.maxMilliamps = budget;
      for (Stream s : streams) {
        for (Ci c : cis) {
          for (uint32_t t = 0; t < 4000; t += 97) {
            render(s, c, t, frame, n, opt);
            ++frames;
            uint32_t ma = estimateMilliamps(frame, n, opt);
            uint32_t idle = static_cast<uint32_t>(n) * opt.idleMilliampsPerLed;
            if (ma > (budget > idle ? budget : idle)) allUnder = false;
            if (s == Stream::Live && budget >= idle + 60 && frame[0].r == 0) limitedLiveIsStillRed = false;
          }
        }
      }
    }
  }
  CHECK(allUnder);
  CHECK(limitedLiveIsStillRed);
  printf("  current limit checked on %ld frames\n", frames);

  // Without a limit, a 16-LED ring at full live red would draw about 12*20+16 mA; a 450 mA cap leaves it alone.
  RenderOptions usb;
  usb.maxMilliamps = 450;
  render(Stream::Live, Ci::Passing, 1500, f, 16, usb);
  CHECK(f[0].r == 255);
  // A 64-LED ring must be scaled down to fit 450 mA.
  render(Stream::Live, Ci::Passing, 1500, frame, 64, usb);
  CHECK(frame[0].r < 255 && frame[0].r > 0);
  CHECK(estimateMilliamps(frame, 64, usb) <= 450);
}

// ---------------------------------------------------------------- HTTP parsing
static HttpRequest::Status feedAll(HttpRequest& r, const std::string& s, size_t chunk) {
  HttpRequest::Status st = HttpRequest::Status::NeedMore;
  for (size_t i = 0; i < s.size() && st == HttpRequest::Status::NeedMore; i += chunk) {
    st = r.feed(s.data() + i, std::min(chunk, s.size() - i));
  }
  return st;
}

static void testHttp() {
  const std::string post =
      "POST /stream?x=1 HTTP/1.1\r\nHost: lamp\r\nx-lamp-token:   s3cret  \r\nContent-Type: application/json\r\n"
      "content-length: 17\r\n\r\n{\"state\":\"live\"}\n";
  for (size_t chunk : {1, 2, 3, 7, 64, 4096}) {
    HttpRequest r;
    CHECK(feedAll(r, post, chunk) == HttpRequest::Status::Done);
    CHECK_STR(r.method(), "POST");
    CHECK_STR(r.path(), "/stream");
    CHECK(r.hasToken());
    CHECK_STR(r.token(), "s3cret");
    CHECK(r.bodyLength() == 17);
    CHECK_STR(r.body(), "{\"state\":\"live\"}\n");
  }

  HttpRequest get;
  CHECK(feedAll(get, "GET /status HTTP/1.1\r\nHost: x\r\n\r\n", 5) == HttpRequest::Status::Done);
  CHECK_STR(get.path(), "/status");
  CHECK(!get.hasToken());

  HttpRequest partial;
  CHECK(feedAll(partial, "POST /ci HTTP/1.1\r\nContent-Length: 10\r\n\r\n{\"st", 4) == HttpRequest::Status::NeedMore);

  struct Bad {
    std::string text;
    int code;
  };
  const std::vector<Bad> bad = {
      {"POST /ci HTTP/1.1\r\n\r\n", 411},
      {"POST /ci HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n", 411},
      {"POST /ci HTTP/1.1\r\nContent-Length: 257\r\n\r\n", 413},
      {"POST /ci HTTP/1.1\r\nContent-Length: 12a\r\n\r\n", 400},
      {"POST /ci HTTP/1.1\r\nContent-Length: 3\r\nContent-Length: 4\r\n\r\n", 400},
      {"GET status HTTP/1.1\r\n\r\n", 400},
      {"GET /status\r\n\r\n", 400},
      {"get /status HTTP/1.1\r\n\r\n", 400},
      {"GETTINGLONG /status HTTP/1.1\r\n\r\n", 405},
      {"GET /status HTTP/1.1\r\nNoColonHere\r\n\r\n", 400},
      {"GET /" + std::string(80, 'a') + " HTTP/1.1\r\n\r\n", 400},
      {"GET /status HTTP/1.1\r\nX-Lamp-Token: " + std::string(65, 't') + "\r\n\r\n", 400},
      {"GET /status HTTP/1.1\r\nX-Pad: " + std::string(1100, 'p') + "\r\n\r\n", 431},
  };
  for (const Bad& b : bad) {
    HttpRequest r;
    HttpRequest::Status st = feedAll(r, b.text, 9);
    CHECK(st == HttpRequest::Status::Error);
    CHECK(r.errorCode() == b.code);
    if (r.errorCode() != b.code) fprintf(stderr, "  for request %.40s got %d\n", b.text.c_str(), r.errorCode());
  }

  // Random bytes and damaged copies of good requests: must never crash or read out of bounds
  // (AddressSanitizer checks that), and must end in NeedMore, Done or Error.
  std::mt19937 rng(42);
  long done = 0, errors = 0;
  for (int iter = 0; iter < 200000; ++iter) {
    std::string s = post;
    if (iter % 2 == 0) {
      s.resize(rng() % 1400);
      std::generate(s.begin(), s.end(), [&rng] { return static_cast<char>(rng() & 0xFF); });
    } else {
      for (int k = 0; k < 3; ++k) s[rng() % s.size()] = static_cast<char>(rng() & 0xFF);
    }
    HttpRequest r;
    HttpRequest::Status st = feedAll(r, s, 1 + rng() % 64);
    done += st == HttpRequest::Status::Done;
    errors += st == HttpRequest::Status::Error;
  }
  printf("  HTTP fuzz: 200000 inputs, %ld parsed, %ld rejected\n", done, errors);
  CHECK(done > 0 && errors > 0);
}

// ---------------------------------------------------------------- JSON fields
static void testJson() {
  char out[16];
  auto get = [&](const char* json, const char* key) { return jsonGetString(json, strlen(json), key, out, sizeof(out)); };
  CHECK(get("{\"state\":\"live\"}", "state") && strcmp(out, "live") == 0);
  CHECK(get("  {\n \"a\" : 1, \"b\": true, \"c\": null, \"state\" : \"off\\\"line\" }", "state") &&
        strcmp(out, "off\"line") == 0);
  CHECK(get("{\"x\":\"a\\\\b\\/c\\n\",\"state\":\"ok\"}", "x") && strcmp(out, "a\\b/c\n") == 0);
  CHECK(!get("{\"state\":1}", "state"));
  CHECK(!get("{\"other\":\"live\"}", "state"));
  CHECK(!get("{\"state\":\"0123456789abcdefXYZ\"}", "state"));  // does not fit in 16 bytes
  CHECK(!get("{\"n\":{\"state\":\"live\"}}", "state"));          // nested objects are not read
  CHECK(!get("[\"state\",\"live\"]", "state"));
  CHECK(!get("{\"state\":\"li\\u0076e\"}", "state"));
  CHECK(!get("{\"state\":\"live", "state"));
  CHECK(!get("", "state"));
  CHECK(constantTimeEquals("abc", "abc"));
  CHECK(!constantTimeEquals("abc", "abd"));
  CHECK(!constantTimeEquals("abc", "abcd"));
  CHECK(!constantTimeEquals("", "x"));
}

// ---------------------------------------------------------------- router
static Response send(LampState& st, const std::string& raw, uint32_t now, const char* token) {
  HttpRequest r;
  Response res;
  if (feedAll(r, raw, 13) == HttpRequest::Status::Done) {
    route(r, st, now, token, &res);
  } else {
    errorResponse(r.errorCode() ? r.errorCode() : 400, &res);
  }
  return res;
}

static std::string postReq(const char* path, const std::string& body, const char* token) {
  std::string s = std::string("POST ") + path + " HTTP/1.1\r\n";
  if (token != nullptr) s += std::string("X-Lamp-Token: ") + token + "\r\n";
  s += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
  return s;
}

static void testRouter() {
  LampState st;
  Response r = send(st, "GET /status HTTP/1.1\r\n\r\n", 5000, "tok");
  CHECK(r.code == 200);
  CHECK_STR(r.body, "{\"stream\":\"unknown\",\"ci\":\"unknown\",\"streamAgeS\":-1,\"ciAgeS\":-1,\"liveForS\":0,\"uptimeS\":5}");

  CHECK(send(st, postReq("/stream", "{\"state\":\"live\"}", nullptr), 6000, "tok").code == 401);
  CHECK(send(st, postReq("/stream", "{\"state\":\"live\"}", "nope"), 6000, "tok").code == 401);
  CHECK(st.stream(6000) == Stream::Unknown);
  CHECK(send(st, postReq("/stream", "{\"state\":\"live\"}", "tok"), 6000, "tok").code == 200);
  CHECK(send(st, postReq("/ci", "{\"state\":\"failing\"}", "tok"), 7000, "tok").code == 200);
  r = send(st, "GET /status HTTP/1.1\r\n\r\n", 66000, "tok");
  CHECK_STR(r.body, "{\"stream\":\"live\",\"ci\":\"failing\",\"streamAgeS\":60,\"ciAgeS\":59,\"liveForS\":60,\"uptimeS\":66}");

  // Token turned off: anyone on the network may post.
  CHECK(send(st, postReq("/stream", "{\"state\":\"offline\"}", nullptr), 67000, "").code == 200);
  CHECK(st.stream(67000) == Stream::Offline);

  CHECK(send(st, postReq("/stream", "{\"state\":\"maybe\"}", "tok"), 1, "tok").code == 400);
  CHECK(send(st, postReq("/ci", "{\"state\":true}", "tok"), 1, "tok").code == 400);
  CHECK(send(st, postReq("/ci", "not json", "tok"), 1, "tok").code == 400);
  CHECK(send(st, postReq("/status", "{}", "tok"), 1, "tok").code == 405);
  CHECK(send(st, "GET /ci HTTP/1.1\r\n\r\n", 1, "tok").code == 405);
  CHECK(send(st, "GET /nothing HTTP/1.1\r\n\r\n", 1, "tok").code == 404);
  CHECK(send(st, "DELETE /stream HTTP/1.1\r\n\r\n", 1, "tok").code == 405);

  char out[400];
  Response ok;
  ok.code = 200;
  strcpy(ok.body, "{\"ok\":true}");
  size_t n = formatResponse(ok, out, sizeof(out));
  CHECK(n > 0 && strncmp(out, "HTTP/1.1 200 OK\r\n", 17) == 0);
  CHECK(strstr(out, "Content-Length: 11\r\n") != nullptr);
  CHECK(strcmp(out + n - 11, "{\"ok\":true}") == 0);
  CHECK(formatResponse(ok, out, 20) == 0);
}

// ---------------------------------------------------------------- GitHub runs scanner
static GhRunsScanner scan(const std::string& s, size_t chunk) {
  GhRunsScanner g;
  for (size_t i = 0; i < s.size() && g.result() == GhRunsScanner::Result::NeedMore; i += chunk) {
    g.feed(s.data() + i, std::min(chunk, s.size() - i));
  }
  return g;
}

static void testGhRuns() {
  struct Case {
    const char* file;
    GhRunsScanner::Result result;
    Ci ci;
    const char* status;
    const char* conclusion;
  };
  const Case cases[] = {
      {"runs-success.json", GhRunsScanner::Result::Found, Ci::Passing, "completed", "success"},
      {"runs-failure.json", GhRunsScanner::Result::Found, Ci::Failing, "completed", "failure"},
      {"runs-in-progress.json", GhRunsScanner::Result::Found, Ci::Running, "in_progress", ""},
      {"runs-cancelled.json", GhRunsScanner::Result::Found, Ci::Unknown, "completed", "cancelled"},
      {"runs-decoy.json", GhRunsScanner::Result::Found, Ci::Passing, "completed", "success"},
      {"runs-empty.json", GhRunsScanner::Result::NoRuns, Ci::Unknown, "", ""},
  };
  for (const Case& c : cases) {
    std::string text = fixture(c.file);
    CHECK(!text.empty());
    for (size_t chunk = 1; chunk <= text.size(); chunk = chunk < 16 ? chunk + 1 : chunk * 2) {
      GhRunsScanner g = scan(text, chunk);
      bool ok = g.result() == c.result && g.toCi() == c.ci && strcmp(g.status(), c.status) == 0 &&
                strcmp(g.conclusion(), c.conclusion) == 0;
      CHECK(ok);
      if (!ok) {
        fprintf(stderr, "  %s chunk %zu: result %d status '%s' conclusion '%s'\n", c.file, chunk,
                static_cast<int>(g.result()), g.status(), g.conclusion());
        break;
      }
    }
  }

  // Only the first run counts: runs-failure.json has a failure followed by a success.
  CHECK(scan(fixture("runs-failure.json"), 4096).toCi() == Ci::Failing);

  CHECK(scan("[1,2]", 1).result() == GhRunsScanner::Result::Error);
  CHECK(scan("{\"message\":\"Not Found\",\"documentation_url\":\"x\"}", 3).result() == GhRunsScanner::Result::NoRuns);
  CHECK(scan("{\"workflow_runs\":[{\"id\":1}]}", 2).result() == GhRunsScanner::Result::Error);
  CHECK(scan("{\"a\":}", 1).result() != GhRunsScanner::Result::Found);
  CHECK(scan("{\"a\":[" + std::string(40, '[') + "]}", 1).result() == GhRunsScanner::Result::Error);
  CHECK(scan("{\"workflow_runs\":[{\"status\":\"completed\",\"conclusion\":\"failure\"", 5).result() ==
        GhRunsScanner::Result::NeedMore);

  // Damaged copies of the fixtures: no crash, no out-of-bounds access, no hang.
  std::mt19937 rng(7);
  const std::string base = fixture("runs-decoy.json");
  long found = 0;
  for (int iter = 0; iter < 30000; ++iter) {
    std::string s = base;
    int edits = 1 + static_cast<int>(rng() % 4);
    for (int k = 0; k < edits; ++k) s[rng() % s.size()] = static_cast<char>(rng() & 0xFF);
    GhRunsScanner g = scan(s, 1 + rng() % 200);
    found += g.result() == GhRunsScanner::Result::Found;
  }
  printf("  GitHub scanner fuzz: 30000 damaged inputs, %ld still found a run\n", found);
}

int main() {
  testState();
  testRender();
  testHttp();
  testJson();
  testRouter();
  testGhRuns();
  printf("%d checks, %d failed\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
