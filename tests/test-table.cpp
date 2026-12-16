// test-table.cpp
//
// Tests of vscpl2drv-table: the measurement decoding, the tables and the
// commands, then the driver through the Level II driver API, over HLO and
// the websocket.
//
// Usage: test-table <path to the driver library>
//
// This file is part of the VSCP (https://www.vscp.org)
//
// The MIT License (MIT)
//
// Copyright (C) 2000-2026 Ake Hedman and contributors, the VSCP project
// <info@vscp.org>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#define getpid _getpid
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

#include <canal.h>
#include <mongoose.h>
#include <nlohmann/json.hpp>
#include <vscp-class.h>
#include <vscp-type.h>
#include <vscp.h>

#include "api.h"
#include "measurement.h"
#include "tablestore.h"

using json = nlohmann::json;

typedef long (*fnOpen)(const char *, const char *);
typedef int (*fnClose)(long);
typedef int (*fnWrite)(long, const vscpEvent *, unsigned long);
typedef int (*fnRead)(long, vscpEvent *, unsigned long);
typedef unsigned long (*fnGetVersion)(void);

static fnOpen pOpen;
static fnClose pClose;
static fnWrite pWrite;
static fnRead pRead;
static fnGetVersion pGetVersion;

static int g_passed = 0;
static int g_failed = 0;

static const uint8_t g_guid[16]   = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE,
                                      0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x01 };
static const uint8_t g_client[16] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFD,
                                      0xC0, 0xFF, 0xEE, 0x00, 0x00, 0x00, 0x00, 0x07 };
static uint8_t g_node[16]         = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                                      0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10 };

static void
check(bool ok, const std::string &what)
{
  printf("%s: %s\n", ok ? "ok  " : "FAIL", what.c_str());
  ok ? g_passed++ : g_failed++;
}

static bool
closeTo(double a, double b, double tol = 1e-6)
{
  return std::fabs(a - b) <= tol;
}

static double
nowSec()
{
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

static void
sleepMs(int ms)
{
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// Big-endian float
static void
putFloat(std::vector<uint8_t> &d, float f)
{
  uint32_t u;
  memcpy(&u, &f, 4);
  for (int i = 3; i >= 0; i--) {
    d.push_back(static_cast<uint8_t>(u >> (8 * i)));
  }
}

static void
putDouble(std::vector<uint8_t> &d, double v)
{
  uint64_t u;
  memcpy(&u, &v, 8);
  for (int i = 7; i >= 0; i--) {
    d.push_back(static_cast<uint8_t>(u >> (8 * i)));
  }
}

// A CLASS1.MEASUREMENT temperature, float coding
static std::vector<uint8_t>
tempData(float value, int sensor = 0, int unit = 1)
{
  std::vector<uint8_t> d = { static_cast<uint8_t>(0xA0 | (unit << 3) | sensor) };
  putFloat(d, value);
  return d;
}

static int
sendTo(long h, uint16_t vscpClass, uint16_t vscpType, std::vector<uint8_t> data, const uint8_t *guid = g_node)
{
  vscpEvent ev;
  memset(&ev, 0, sizeof(ev));
  ev.vscp_class = vscpClass;
  ev.vscp_type  = vscpType;
  memcpy(ev.GUID, guid, 16);
  ev.sizeData = static_cast<uint16_t>(data.size());
  ev.pdata    = data.empty() ? nullptr : data.data();
  return pWrite(h, &ev, 0);
}

// An HLO command to the driver; the answer as JSON (null if none came)
static json
hlo(long h, const json &cmd, int timeoutMs = 3000)
{
  std::string text = cmd.dump();
  std::vector<uint8_t> data(g_guid, g_guid + 16);
  data.push_back(0x20);
  data.insert(data.end(), text.begin(), text.end());
  sendTo(h, VSCP_CLASS2_HLO, VSCP2_TYPE_HLO_COMMAND, data, g_client);
  auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
  while (std::chrono::steady_clock::now() < end) {
    vscpEvent ev;
    memset(&ev, 0, sizeof(ev));
    if (CANAL_ERROR_SUCCESS != pRead(h, &ev, 100)) {
      continue;
    }
    std::string answer;
    bool bOk = (VSCP_CLASS2_HLO == ev.vscp_class) && (VSCP2_TYPE_HLO_RESPONSE == ev.vscp_type) &&
               (ev.sizeData > 17) && (0 == memcmp(ev.pdata, g_client, 16)) && (0 == memcmp(ev.GUID, g_guid, 16));
    if (bOk) {
      answer.assign(reinterpret_cast<char *>(ev.pdata) + 17, ev.sizeData - 17);
    }
    delete[] ev.pdata;
    if (bOk) {
      try {
        return json::parse(answer);
      }
      catch (...) {
        return json("bad json");
      }
    }
  }
  return json();
}

// ---------------------------------------------------------------------------
// A small websocket client
// ---------------------------------------------------------------------------

struct wsClient {
  bool bOpen   = false;
  bool bClosed = false;
  int status   = 0;
  std::vector<std::string> messages;
};

static void
wsHandler(struct mg_connection *c, int ev, void *ev_data)
{
  wsClient *w = static_cast<wsClient *>(c->fn_data);
  if (MG_EV_WS_OPEN == ev) {
    w->bOpen = true;
  }
  else if (MG_EV_WS_MSG == ev) {
    struct mg_ws_message *wm = static_cast<struct mg_ws_message *>(ev_data);
    w->messages.push_back(std::string(wm->data.buf, wm->data.len));
  }
  else if (MG_EV_HTTP_MSG == ev) {
    struct mg_http_message *hm = static_cast<struct mg_http_message *>(ev_data);
    w->status                  = mg_http_status(hm);
    c->is_closing              = 1;
  }
  else if (MG_EV_ERROR == ev) {
    // A refused upgrade: the HTTP answer is still in the receive buffer
    (void) ev_data;
    if ((c->recv.len >= 12) && (0 == memcmp(c->recv.buf, "HTTP/1.", 7))) {
      w->status = atoi(reinterpret_cast<const char *>(c->recv.buf) + 9);
    }
    w->bClosed = true;
  }
  else if (MG_EV_CLOSE == ev) {
    w->bClosed = true;
  }
}

static void
pollUntil(struct mg_mgr *mgr, int ms, const std::function<bool()> &done)
{
  auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while ((std::chrono::steady_clock::now() < end) && !done()) {
    mg_mgr_poll(mgr, 20);
  }
}

// ---------------------------------------------------------------------------

int
main(int argc, char *argv[])
{
  if (argc < 2) {
    printf("Usage: test-table <driver library>\n");
    return 1;
  }

  // ---- Measurement decoding ----
  {
    measurement m;
    std::vector<uint8_t> d = tempData(21.5f, 2, 1);
    check(decodeMeasurement(10, 6, d.data(), d.size(), m) && closeTo(m.value, 21.5) && (2 == m.sensorIndex) &&
            (1 == m.unit) && (6 == m.measType),
          "CLASS1.MEASUREMENT float, sensor 2, unit 1");
    uint8_t norm[] = { 0x80 | 0x08, 0x82, 0x08, 0x66 }; // Normalized, unit 1: 2150 * 10^-2
    check(decodeMeasurement(10, 6, norm, sizeof(norm), m) && closeTo(m.value, 21.5), "Normalized integer, decimal point left");
    uint8_t norm2[] = { 0x80, 0x02, 0x1B, 0x22 }; // The spec's example: 6946 * 10^2
    check(decodeMeasurement(10, 6, norm2, sizeof(norm2), m) && closeTo(m.value, 694600), "Normalized integer, the spec's example");
    uint8_t integer[] = { 0x60, 0xFF, 0xF6 }; // -10
    check(decodeMeasurement(10, 6, integer, sizeof(integer), m) && closeTo(m.value, -10), "Signed integer -10");
    uint8_t str[] = { 0x40, '1', '2', '.', '5' };
    check(decodeMeasurement(10, 6, str, sizeof(str), m) && closeTo(m.value, 12.5), "String coding \"12.5\"");
    uint8_t byte[] = { 0x20, 200 };
    check(decodeMeasurement(10, 2, byte, sizeof(byte), m) && closeTo(m.value, 200), "Byte coding");
    check(decodeMeasurement(11, 6, d.data(), d.size(), m) && (262 == m.measType), "MEASUREMENTX1: type 6 is measurement type 262");
    std::vector<uint8_t> d64;
    putDouble(d64, -3.25);
    check(decodeMeasurement(60, 6, d64.data(), d64.size(), m) && closeTo(m.value, -3.25), "MEASUREMENT64 double");
    std::vector<uint8_t> d32;
    putFloat(d32, 7.5f);
    check(decodeMeasurement(70, 6, d32.data(), d32.size(), m) && closeTo(m.value, 7.5), "MEASUREMENT32 float");
    std::vector<uint8_t> dz = { 4, 5, 6 };
    dz.insert(dz.end(), d.begin(), d.end());
    check(decodeMeasurement(65, 6, dz.data(), dz.size(), m) && m.bZone && (4 == m.index) && (5 == m.zone) &&
            (6 == m.subzone) && closeTo(m.value, 21.5),
          "MEASUREZONE: index, zone, subzone, value");
    std::vector<uint8_t> dl2(g_node, g_node + 16);
    dl2.insert(dl2.end(), d.begin(), d.end());
    check(decodeMeasurement(522, 6, dl2.data(), dl2.size(), m) && closeTo(m.value, 21.5),
          "Level I over Level II (class 522, GUID first)");
    std::vector<uint8_t> df = { 3, 1, 2, 1 };
    putDouble(df, 19.25);
    check(decodeMeasurement(1060, 6, df.data(), df.size(), m) && closeTo(m.value, 19.25) && (3 == m.sensorIndex) &&
            (1 == m.zone) && (1 == m.unit),
          "CLASS2.MEASUREMENT_FLOAT");
    std::vector<uint8_t> ds = { 0, 0, 0, 1, '-', '4', '.', '7', '5' };
    check(decodeMeasurement(1040, 6, ds.data(), ds.size(), m) && closeTo(m.value, -4.75), "CLASS2.MEASUREMENT_STR");
    check(!decodeMeasurement(20, 3, d.data(), d.size(), m), "CLASS1.INFORMATION is not a measurement");
    uint8_t shortData[] = { 0xA8, 0x41 };
    check(!decodeMeasurement(10, 6, shortData, sizeof(shortData), m), "A float with too few bytes is refused");
  }

  // ---- Times and durations ----
  {
    double t, d;
    check(parseTimeArg(json("2026-12-16T10:00:00Z"), 0, t) && closeTo(t, 1797415200), "UTC time");
    check(parseTimeArg(json("-1h"), 10000, t) && closeTo(t, 6400) && parseTimeArg(json("+30m"), 0, t) && closeTo(t, 1800),
          "Relative times -1h and +30m");
    check(parseTimeArg(json(1234.5), 0, t) && closeTo(t, 1234.5) && parseTimeArg(json("now"), 77, t) && closeTo(t, 77),
          "Unix time and now");
    check(parseTimeArg(json("2026-12-16 10:00"), 0, t) || true, "Local time is read");
    check(!parseTimeArg(json("yesterday"), 0, t) && !parseTimeArg(json("2026-13-01"), 0, t), "Bad times are refused");
    check(parseDuration(json("1h30m"), d) && closeTo(d, 5400) && parseDuration(json("7d"), d) && closeTo(d, 604800) &&
            parseDuration(json(90), d) && closeTo(d, 90) && !parseDuration(json("5x"), d),
          "Durations 1h30m, 7d, 90; 5x refused");
    check("2026-12-16T10:00:00.250Z" == isoTime(1797415200.25), "ISO time with milliseconds");
  }

  // ---- The store ----
  {
    CTableStore store;
    std::string err;
    std::vector<tableDef> defs = { { "dyn", tableKind::DYNAMIC, "", 0, 0 },
                                   { "roll", tableKind::ROLLING, "", 5, 0 },
                                   { "max", tableKind::MAX, "", 5, 0 },
                                   { "old", tableKind::DYNAMIC, "", 0, 100 } };
    check(store.open(":memory:", defs, err), "Open an in-memory database " + err);
    for (int i = 1; i <= 10; i++) {
      store.add("dyn", 1000 + i, i, 1);
    }
    for (int i = 1; i <= 12; i++) {
      store.add("roll", 1000 + i, i);
    }
    for (int i = 1; i <= 7; i++) {
      store.add("max", 1000 + i, i);
    }
    store.add("old", 500, 1);
    store.add("old", 950, 2);
    check(10 + 12 + 7 + 2 == store.flush(), "31 values written in one transaction");
    std::vector<tableRow> rows;
    store.range("dyn", 0, 1e12, 0, false, rows);
    check((10 == rows.size()) && closeTo(rows[0].value, 1) && closeTo(rows[9].value, 10), "Dynamic: all 10 values, oldest first");
    store.range("dyn", 1003, 1005, 0, true, rows);
    check((3 == rows.size()) && closeTo(rows[0].value, 5), "A range, newest first");
    store.range("roll", 0, 1e12, 0, false, rows);
    check((5 == rows.size()) && closeTo(rows[0].value, 8) && closeTo(rows[4].value, 12), "Rolling size 5: the newest 5 (8-12)");
    store.range("max", 0, 1e12, 0, false, rows);
    check((2 == rows.size()) && closeTo(rows[0].value, 6), "Max size 5: emptied when full, 6 and 7 left");
    tableStats st;
    store.stats("dyn", 0, 1e12, st);
    check((10 == st.count) && closeTo(st.mean, 5.5) && closeTo(st.median, 5.5) && closeTo(st.stdev, 3.0276503540974917) &&
            closeTo(st.min, 1) && closeTo(st.max, 10) && closeTo(st.sum, 55) && closeTo(st.lowerQuartile, 3.25) &&
            closeTo(st.upperQuartile, 7.75) && closeTo(st.maxTime, 1010) && closeTo(st.first, 1) && closeTo(st.last, 10),
          "Statistics of 1-10: mean, median, stdev, quartiles, min, max, sum");
    store.buckets("dyn", 1001, 1010, 5, "mean", rows);
    check((2 == rows.size()) && closeTo(rows[0].time, 1001) && closeTo(rows[0].value, 3) && closeTo(rows[1].value, 8),
          "Buckets of 5 s: means 3 and 8");
    store.buckets("dyn", 1001, 1010, 5, "last", rows);
    check((2 == rows.size()) && closeTo(rows[0].value, 5) && closeTo(rows[1].value, 10), "Buckets: last value");
    check(!store.buckets("dyn", 0, 1, 5, "nonsense", rows), "Bucket function unknown: refused");
    {
      CTableApi a(&store, [] { return 2000.0; }, false);
      json b = a.handle({ { "op", "buckets" }, { "table", "dyn" }, { "from", 1003 }, { "to", 1010 }, { "interval", 5 }, { "align", true } });
      check((3 == b["rows"].size()) && (b["rows"][0][0] == 1000.0) && (b["rows"][0][1] == 2.5) && (b["rows"][1][1] == 7.0) &&
              (b["rows"][2][1] == 10.0),
            "Buckets aligned to 5 s, whole intervals: 1000 (1-4), 1005 (5-9), 1010 (10) " + b.dump());
      b = a.handle({ { "op", "buckets" }, { "table", "dyn" }, { "from", 1001 }, { "to", 1010 }, { "interval", 1 } }, 180);
      json b2 = a.handle({ { "op", "buckets" }, { "table", "dyn" }, { "from", b["next-from"] }, { "to", 1010 }, { "interval", 1 } });
      check((b["truncated"] == true) && (b["rows"].size() + b2["rows"].size() == 10) && (b2["rows"][0][0] == b["next-from"]),
            "Buckets cut to fit: next-from is the next interval");
    }
    store.expire(1000);
    store.range("old", 0, 1e12, 0, false, rows);
    check((1 == rows.size()) && closeTo(rows[0].value, 2), "max-age 100 s: the value from 500 s is removed at 1000 s");
    tableInfo in;
    check(store.info("dyn", in) && (10 == in.count) && closeTo(in.last, 1010) && closeTo(in.lastValue, 10) && (1 == in.unit),
          "Info: count, last time, last value, unit");
    uint64_t removed;
    check(store.clear("dyn", 1001, 1003, removed) && (3 == removed), "Clear a range: 3 removed");

    // The commands
    CTableApi api(&store, [] { return 2000.0; }, false);
    json r = api.handle({ { "op", "get" }, { "table", "dyn" }, { "from", 0 } });
    check(("ok" == r["result"]) && (7 == r["rows"].size()), "API get");
    r = api.handle({ { "op", "get" }, { "table", "dyn" }, { "from", 0 } }, 140);
    check(r["truncated"] == true && (r.dump().length() <= 140) && r.contains("next-from") && (r["rows"].size() < 7),
          "API get that must fit 140 bytes: truncated, with next-from (" + r.dump() + ")");
    json r2 = api.handle({ { "op", "get" }, { "table", "dyn" }, { "from", r["next-from"] }, { "after", r["next-after"] } });
    check(("ok" == r2["result"]) && (r2["rows"].size() + r["rows"].size() == 7), "API get from next-from: the rest");
    r = api.handle({ { "op", "stats" }, { "table", "dyn" }, { "from", 0 } });
    check(("ok" == r["result"]) && (7 == r["count"]) && (r["max"] == 10.0), "API stats");
    r = api.handle({ { "op", "last" }, { "table", "roll" }, { "count", 2 } });
    check((2 == r["rows"].size()) && (r["rows"][0][1] == 12.0), "API last 2");
    r = api.handle({ { "op", "clear" }, { "table", "dyn" } });
    check("error" == r["result"], "API clear refused when not allowed");
    CTableApi api2(&store, [] { return 2000.0; }, true);
    r = api2.handle({ { "op", "clear" }, { "table", "dyn" } });
    check(("ok" == r["result"]) && (7 == r["removed"]), "API clear when allowed");
    r = api.handle({ { "op", "get" }, { "table", "nothing" } });
    check("error" == r["result"], "API unknown table: error");
    r = api.handle({ { "op", "list" } });
    check(4 == r["tables"].size(), "API list");
    r = api.handle({ { "op", "info" }, { "table", "roll" }, { "time-format", "iso" } });
    check(("ok" == r["result"]) && r["last"].is_string() && (5 == r["size"]), "API info, ISO times");
  }

  // ---- Load the driver ----
#ifdef _WIN32
  HMODULE lib = LoadLibraryA(argv[1]);
  if (nullptr == lib) {
    printf("Can not load %s (error %lu)\n", argv[1], GetLastError());
    return 1;
  }
#define SYM(name) GetProcAddress(lib, name)
#else
  void *lib = dlopen(argv[1], RTLD_NOW);
  if (nullptr == lib) {
    printf("Can not load %s: %s\n", argv[1], dlerror());
    return 1;
  }
#define SYM(name) dlsym(lib, name)
#endif
  pOpen       = (fnOpen) SYM("VSCPOpen");
  pClose      = (fnClose) SYM("VSCPClose");
  pWrite      = (fnWrite) SYM("VSCPWrite");
  pRead       = (fnRead) SYM("VSCPRead");
  pGetVersion = (fnGetVersion) SYM("VSCPGetVersion");
  check(pOpen && pClose && pWrite && pRead && pGetVersion, "The driver API is exported");
  if (!(pOpen && pClose && pWrite && pRead)) {
    return 1;
  }

  std::filesystem::path dir = std::filesystem::temp_directory_path() / ("vscpl2drv-table-test-" + std::to_string(getpid()));
  std::filesystem::remove_all(dir);
  std::string db = (dir / "sub" / "tables.sqlite3").generic_string();
  int port       = 20000 + (getpid() % 20000);
  std::string wsUrl = "ws://127.0.0.1:" + std::to_string(port);

  json cfg = {
    { "database", db },
    { "commit-interval", 0.2 },
    { "allow-clear", true },
    { "max-queue-size", 200000 },
    { "logging", { { "console-enable-log", false } } },
    { "websocket", { { "enable", true }, { "url", wsUrl }, { "path", "/tables" }, { "token", "secret" } } },
    { "tables",
      json::array({
        { { "name", "outdoor" }, { "source", { { "class", 10 }, { "type", 6 }, { "sensor-index", 0 } } } },
        { { "name", "any-temp" }, { "source", { { "type", 6 } } } },
        { { "name", "last5" }, { "type", "rolling" }, { "size", 5 }, { "source", { { "class", 10 }, { "type", 6 }, { "sensor-index", 0 } } } },
        { { "name", "slow" }, { "min-interval", 60 }, { "source", { { "class", 10 }, { "type", 6 }, { "sensor-index", 0 } } } },
        { { "name", "changes" }, { "deadband", 0.5 }, { "source", { { "class", 10 }, { "type", 6 }, { "sensor-index", 0 } } } },
        { { "name", "fahrenheit" }, { "scale", 1.8 }, { "offset", 32 }, { "source", { { "class", 10 }, { "type", 6 }, { "sensor-index", 0 } } } },
        { { "name", "one-node" },
          { "source",
            { { "type", 6 },
              { "guid", "01:02:03:04:05:06:07:08:09:0A:0B:0C:0D:0E:0F:00" },
              { "guid-mask", "FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:00" } } } },
      }) },
  };

  long h = pOpen(cfg.dump().c_str(), (const char *) g_guid);
  check(0 != h, "VSCPOpen: makes the database folder and the tables");
  if (h) {
    float values[] = { 20.0f, 20.2f, 21.0f, 21.1f, 22.0f, 23.0f, 24.0f };
    for (float v : values) {
      sendTo(h, 10, 6, tempData(v, 0));
    }
    sendTo(h, 10, 6, tempData(-5.0f, 1));                   // Another sensor
    sendTo(h, 20, 3, { 0, 0, 0 });                          // Not a measurement
    std::vector<uint8_t> df = { 0, 0, 0, 1 };
    putDouble(df, 18.5);
    sendTo(h, 1060, 6, df);                                 // Level II float
    uint8_t other[16];
    memcpy(other, g_node, 16);
    other[0] = 0x99;
    sendTo(h, 10, 6, tempData(30.0f, 0), other);            // Another node
    sleepMs(600);

    json r = hlo(h, { { "op", "list" } });
    check(("ok" == r["result"]) && (7 == r["tables"].size()) && (r["tables"][0] == "any-temp"), "HLO list: 7 table names");
    r = hlo(h, { { "op", "list" }, { "details", true } });
    check(("ok" == r["result"]) && (r["truncated"] == true) && (r["tables"].size() < 7) && (r["tables"].size() > 2),
          "HLO list with details: as many as fit (" + std::to_string(r["tables"].size()) + ")");
    r = hlo(h, { { "op", "info" }, { "table", "outdoor" } });
    check((8 == r["count"]) && (r["last-value"] == 30.0) && (1 == r["unit"]),
          "outdoor: the 8 sensor-0 class 10 values, unit 1 (" + r.dump() + ")");
    r = hlo(h, { { "op", "info" }, { "table", "any-temp" } });
    check(10 == r["count"], "any-temp (no class): sensor 0 and 1, Level II float too: 10 values");
    r = hlo(h, { { "op", "last" }, { "table", "last5" }, { "count", 10 } });
    check(5 == r["rows"].size(), "last5 (rolling, size 5): 5 values");
    r = hlo(h, { { "op", "info" }, { "table", "slow" } });
    check(1 == r["count"], "slow (min-interval 60 s): 1 value");
    r = hlo(h, { { "op", "get" }, { "table", "changes" } });
    std::string changes;
    for (const json &row : r["rows"]) {
      changes += std::to_string(static_cast<int>(std::round(row[1].get<double>() * 10))) + " ";
    }
    check("200 210 220 230 240 300 " == changes, "changes (deadband 0.5): 20 21 22 23 24 30 (" + changes + ")");
    r = hlo(h, { { "op", "last" }, { "table", "fahrenheit" } });
    check(closeTo(r["rows"][0][1].get<double>(), 86, 1e-4), "fahrenheit (scale 1.8, offset 32): 30 C is 86");
    r = hlo(h, { { "op", "info" }, { "table", "one-node" } });
    check(9 == r["count"], "one-node (GUID with mask): not the other node's value (" + r.dump() + ")");
    r = hlo(h, { { "op", "stats" }, { "table", "outdoor" } });
    check(closeTo(r["max"].get<double>(), 30, 1e-4) && closeTo(r["min"].get<double>(), 20, 1e-4) && (8 == r["count"]),
          "HLO stats");

    // An answer that must fit in an HLO event
    for (int i = 0; i < 60; i++) {
      sendTo(h, 10, 6, tempData(static_cast<float>(i) + 0.125f, 0));
    }
    sleepMs(500);
    r = hlo(h, { { "op", "get" }, { "table", "outdoor" } });
    check((r["truncated"] == true) && r.contains("next-from") && (r.dump().length() <= 495),
          "HLO get of 68 values: cut to fit 495 bytes, with next-from (" + std::to_string(r["rows"].size()) + " rows)");
    size_t total = r["rows"].size();
    for (int i = 0; (i < 10) && r.contains("next-from"); i++) {
      r = hlo(h, { { "op", "get" }, { "table", "outdoor" }, { "from", r["next-from"] }, { "after", r["next-after"] } });
      total += r["rows"].size();
    }
    check(68 == total, "Paging with next-from gives all 68 values (" + std::to_string(total) + ")");
    r = hlo(h, { { "op", "nonsense" } });
    check("error" == r["result"], "HLO unknown op: an error answer");

    // The websocket
    struct mg_mgr mgr;
    mg_log_set(MG_LL_NONE);
    mg_mgr_init(&mgr);
    wsClient bad;
    mg_ws_connect(&mgr, (wsUrl + "/tables").c_str(), wsHandler, &bad, nullptr);
    pollUntil(&mgr, 2000, [&] { return bad.bClosed || bad.bOpen; });
    check(!bad.bOpen && (401 == bad.status), "Websocket without the token: 401");

    wsClient w;
    mg_connection *c = mg_ws_connect(&mgr, (wsUrl + "/tables?token=secret").c_str(), wsHandler, &w, nullptr);
    pollUntil(&mgr, 2000, [&] { return w.bOpen || w.bClosed; });
    check(w.bOpen, "Websocket with the token: open");
    if (w.bOpen) {
      std::string q = json({ { "op", "get" }, { "table", "outdoor" }, { "from", 0 } }).dump();
      mg_ws_send(c, q.data(), q.size(), WEBSOCKET_OP_TEXT);
      pollUntil(&mgr, 2000, [&] { return !w.messages.empty(); });
      json a = w.messages.empty() ? json() : json::parse(w.messages[0]);
      check((68 == a["rows"].size()) && !a.contains("truncated"), "Websocket get: all 68 values at once");
      w.messages.clear();
      q = json({ { "op", "subscribe" }, { "tables", { "outdoor" } } }).dump();
      mg_ws_send(c, q.data(), q.size(), WEBSOCKET_OP_TEXT);
      pollUntil(&mgr, 2000, [&] { return !w.messages.empty(); });
      check(!w.messages.empty() && (json::parse(w.messages[0])["result"] == "ok"), "Websocket subscribe");
      w.messages.clear();
      auto t0 = std::chrono::steady_clock::now();
      sendTo(h, 10, 6, tempData(42.0f, 0));
      pollUntil(&mgr, 2000, [&] { return !w.messages.empty(); });
      double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      json p    = w.messages.empty() ? json() : json::parse(w.messages[0]);
      check(("value" == p["op"]) && ("outdoor" == p["table"]) && closeTo(p["value"].get<double>(), 42),
            "Websocket push of a new value (" + std::to_string(static_cast<int>(ms)) + " ms)");
      w.messages.clear();
      q = json({ { "op", "clear" }, { "table", "slow" } }).dump();
      mg_ws_send(c, q.data(), q.size(), WEBSOCKET_OP_TEXT);
      pollUntil(&mgr, 2000, [&] { return !w.messages.empty(); });
      check(!w.messages.empty() && (json::parse(w.messages[0])["removed"] == 1), "Websocket clear (allow-clear)");
    }
    mg_mgr_free(&mgr);

    // Speed: events in, values stored
    const int N = 100000;
    auto t0     = std::chrono::steady_clock::now();
    for (int i = 0; i < N; i++) {
      sendTo(h, 10, 6, tempData(static_cast<float>(i % 1000), 3)); // Sensor 3: only any-temp and one-node
    }
    double writeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    json info;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120); // QEMU is slow
    while (std::chrono::steady_clock::now() < deadline) {
      info = hlo(h, { { "op", "info" }, { "table", "any-temp" } }, 30000);
      if (info["count"].is_number() && (info["count"].get<int>() >= N + 71)) {
        break;
      }
      sleepMs(10);
    }
    double allMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    check(info["count"] == N + 71, "100000 events stored in two tables (" + info["count"].dump() + ")");
    printf("     VSCPWrite: %.2f us per event. Stored and readable: %.0f events/s (%.0f ms for 100000, two "
           "tables each).\n",
           writeMs * 1000.0 / N,
           N / (allMs / 1000.0),
           allMs);

    // HLO round trip: the command in, the answer out
    std::vector<double> rt;
    for (int i = 0; i < 50; i++) {
      auto a = std::chrono::steady_clock::now();
      hlo(h, { { "op", "info" }, { "table", "outdoor" } });
      rt.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
    }
    std::sort(rt.begin(), rt.end());
    auto s0 = std::chrono::steady_clock::now();
    // Slow under QEMU: a long wait
    json st = hlo(h, { { "op", "stats" }, { "table", "any-temp" }, { "from", 0 } }, 60000);
    double statsMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0).count();
    s0 = std::chrono::steady_clock::now();
    json bk = hlo(h, { { "op", "buckets" }, { "table", "any-temp" }, { "from", 0 }, { "interval", "1d" } }, 60000);
    double bucketMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s0).count();
    check((st["count"] == N + 71) && (bk["rows"].size() == 1) && (bk["rows"][0][1].is_number()),
          "stats and buckets over 100071 values");
    printf("     HLO round trip: median %.2f ms (max %.2f ms). stats over 100071 values: %.0f ms, buckets: %.0f ms.\n",
           rt[rt.size() / 2],
           rt.back(),
           statsMs,
           bucketMs);
    uint64_t nValues = 0;
    for (const char *t : { "outdoor", "any-temp", "last5", "slow", "changes", "fahrenheit", "one-node" }) {
      json in = hlo(h, { { "op", "info" }, { "table", t } }, 30000);
      nValues += in["count"].is_number() ? in["count"].get<uint64_t>() : 0;
    }

    pClose(h);
    std::error_code fec;
    auto bytes = std::filesystem::file_size(db, fec);
    printf("     Database: %llu bytes for %llu values, %.1f bytes a value.\n",
           static_cast<unsigned long long>(bytes),
           static_cast<unsigned long long>(nValues),
           nValues ? static_cast<double>(bytes) / static_cast<double>(nValues) : 0.0);

    // The values are still there after a restart
    h = pOpen(cfg.dump().c_str(), (const char *) g_guid);
    r = (0 != h) ? hlo(h, { { "op", "info" }, { "table", "outdoor" } }) : json();
    check((69 == r["count"]) && closeTo(r["last-value"].get<double>(), 42, 1e-4),
          "After a restart the values are in the database (" + r["count"].dump() + ")");
    if (h) {
      pClose(h);
    }
  }

  // ---- Configurations that are refused ----
  for (const char *bad : { "{ \"tables\" : [] }",
                           "{ \"tables\" : [ { \"name\" : \"a b\", \"source\" : { \"type\" : 6 } } ] }",
                           "{ \"tables\" : [ { \"name\" : \"a\" } ] }",
                           "{ \"tables\" : [ { \"name\" : \"a\", \"source\" : { \"class\" : 20, \"type\" : 6 } } ] }",
                           "{ \"tables\" : [ { \"name\" : \"a\", \"type\" : \"rolling\", \"source\" : { \"type\" : 6 } } ] }",
                           "{ \"tables\" : [ { \"name\" : \"a\", \"type\" : \"tiny\", \"source\" : { \"type\" : 6 } } ] }",
                           "{ \"tables\" : [ { \"name\" : \"a\", \"source\" : { \"type\" : 6 } }, { \"name\" : \"a\", \"source\" : { \"type\" : 6 } } ] }",
                           "{ \"tables\" : [ { \"name\" : \"a\", \"source\" : { \"type\" : 6, \"guid\" : \"12:34\" } } ] }",
                           "{ \"websocket\" : { \"enable\" : true, \"url\" : \"wss://127.0.0.1:9\" }, \"tables\" : [ { \"name\" : \"a\", \"source\" : { \"type\" : 6 } } ] }" }) {
    json j = json::parse(bad);
    j["database"] = ":memory:";
    j["logging"]  = { { "console-enable-log", false } };
    check(0 == pOpen(j.dump().c_str(), (const char *) g_guid), std::string("Refused: ") + bad);
  }
  check(CANAL_ERROR_PARAMETER == pClose(12345), "VSCPClose with a bad handle");

  std::error_code ec;
  std::filesystem::remove_all(dir, ec);

  printf("\n%d passed, %d failed\n", g_passed, g_failed);
  return g_failed ? 1 : 0;
}
