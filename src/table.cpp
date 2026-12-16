// table.cpp
//
// The table driver: stores the values of measurement events in tables.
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
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <canal.h>
#include <vscp-class.h>
#include <vscp-type.h>
#include <vscp.h>

#include <spdlog/async.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include "table.h"

using json = nlohmann::json;

// The driver's logger is the default spdlog logger of the library. When an
// instance is closed it is replaced by one without sinks, so a later
// instance in the same process can log and set up its own.
static void
releaseLogger(void)
{
  spdlog::drop("logger");
  spdlog::drop("vscpl2drv-table-idle");
  spdlog::set_default_logger(std::make_shared<spdlog::logger>("vscpl2drv-table-idle"));
}

// A number, also written as a string ("15.16")
static bool
readNumber(const json &j, const char *name, double &value)
{
  if (!j.contains(name)) {
    return false;
  }
  const json &v = j[name];
  if (v.is_number()) {
    value = v.get<double>();
    return true;
  }
  if (v.is_string()) {
    try {
      size_t pos;
      std::string s = v.get<std::string>();
      double d      = std::stod(s, &pos);
      if (pos == s.length()) {
        value = d;
        return true;
      }
    }
    catch (...) {
    }
  }
  spdlog::error("ReadConfig: '{}' must be a number. The default is used.", name);
  return false;
}

// A boolean, also written as "true"/"false"
static bool
readBool(const json &j, const char *name, bool &value)
{
  if (!j.contains(name)) {
    return false;
  }
  const json &v = j[name];
  if (v.is_boolean()) {
    value = v.get<bool>();
    return true;
  }
  if (v.is_string()) {
    std::string s = v.get<std::string>();
    if (("true" == s) || ("false" == s)) {
      value = ("true" == s);
      return true;
    }
  }
  spdlog::error("ReadConfig: '{}' must be true or false. The default is used.", name);
  return false;
}

// An optional number in a range; -1 if it is not there
static bool
readOptInt(const json &j, const char *name, int lo, int hi, int &value, const std::string &what)
{
  if (!j.contains(name)) {
    return true;
  }
  if (!j[name].is_number_integer() || (j[name].get<long long>() < lo) || (j[name].get<long long>() > hi)) {
    spdlog::critical("ReadConfig: {}: '{}' must be {}-{}.", what, name, lo, hi);
    return false;
  }
  value = static_cast<int>(j[name].get<long long>());
  return true;
}

static int
logLevel(const std::string &str, int def)
{
  if (str.find("off") != std::string::npos) {
    return spdlog::level::off;
  }
  if (str.find("crit") != std::string::npos) {
    return spdlog::level::critical;
  }
  if (str.find("err") != std::string::npos) {
    return spdlog::level::err;
  }
  if (str.find("warn") != std::string::npos) {
    return spdlog::level::warn;
  }
  if (str.find("info") != std::string::npos) {
    return spdlog::level::info;
  }
  if (str.find("debug") != std::string::npos) {
    return spdlog::level::debug;
  }
  if (str.find("trace") != std::string::npos) {
    return spdlog::level::trace;
  }
  return def;
}

// 16 bytes as "FF:FF:...:01" (also without colons)
static bool
parseGuid(const std::string &str, uint8_t *guid)
{
  std::string hex;
  for (char c : str) {
    if (':' != c && '-' != c && ' ' != c) {
      hex += c;
    }
  }
  if (32 != hex.length()) {
    return false;
  }
  for (int i = 0; i < 16; i++) {
    char *end;
    std::string b = hex.substr(static_cast<size_t>(i) * 2, 2);
    long v        = strtol(b.c_str(), &end, 16);
    if (*end) {
      return false;
    }
    guid[i] = static_cast<uint8_t>(v);
  }
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// sourceFilter::match
//

bool
sourceFilter::match(const measurement &m, const uint8_t *eventGuid) const
{
  if (classes.empty()) {
    if (m.measType != vscpType) {
      return false;
    }
  }
  else {
    if ((m.vscpType != vscpType) || (std::find(classes.begin(), classes.end(), m.vscpClass) == classes.end())) {
      return false;
    }
  }
  if ((sensorIndex >= 0) && (m.sensorIndex != sensorIndex)) {
    return false;
  }
  if ((unit >= 0) && (m.unit != unit)) {
    return false;
  }
  if ((index >= 0) && (!m.bZone || (m.index != index))) {
    return false;
  }
  if ((zone >= 0) && (!m.bZone || ((m.zone != zone) && (255 != m.zone)))) {
    return false;
  }
  if ((subzone >= 0) && (!m.bZone || ((m.subzone != subzone) && (255 != m.subzone)))) {
    return false;
  }
  if (bGuid) {
    for (int i = 0; i < 16; i++) {
      if ((eventGuid[i] & guidMask[i]) != (guid[i] & guidMask[i])) {
        return false;
      }
    }
  }
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// Constructor / destructor
//

CTableDrv::CTableDrv(void)
{
  m_bDebug = false;
#ifdef _WIN32
  m_dbPath = "C:/ProgramData/vscp/vscpl2drv-table/tables.sqlite3";
#elif defined(__APPLE__)
  m_dbPath = "/usr/local/var/lib/vscp/vscpl2drv-table/tables.sqlite3";
#else
  m_dbPath = "/var/lib/vscp/vscpl2drv-table/tables.sqlite3";
#endif
  m_commitInterval = 1.0;
  m_bHlo           = true;
  m_bAllowClear    = false;
  m_maxQueueSize   = TABLE_MAX_QUEUE;

  m_bConsoleLogEnable = true;
  m_consoleLogLevel   = spdlog::level::info;
  m_consoleLogPattern = "[vscpl2drv-table %c] [%^%l%$] %v";
  m_bFileLogEnable    = false;
  m_fileLogLevel      = spdlog::level::info;
  m_fileLogPattern    = "[vscpl2drv-table %c] [%^%l%$] %v";
#ifdef _WIN32
  m_fileLogPath = "vscpl2drv-table.log";
#else
  m_fileLogPath = "/var/log/vscp/vscpl2drv-table.log";
#endif
  m_fileLogMaxSize  = 5242880;
  m_fileLogMaxFiles = 7;

  memset(m_guid, 0, sizeof(m_guid));
  m_bQuit   = false;
  m_dropped = 0;

  if (nullptr == spdlog::thread_pool()) {
    spdlog::init_thread_pool(8192, 1);
  }
}

CTableDrv::~CTableDrv(void)
{
  close();
  std::lock_guard<std::mutex> lock(m_mutexReceive);
  while (!m_receiveQueue.empty()) {
    vscpEvent *pEvent = m_receiveQueue.front();
    m_receiveQueue.pop_front();
    delete[] pEvent->pdata;
    delete pEvent;
  }
}

///////////////////////////////////////////////////////////////////////////////
// open / close
//

int
CTableDrv::open(const std::string &config, const uint8_t *pguid)
{
  if (nullptr != pguid) {
    memcpy(m_guid, pguid, 16);
  }

  int rv = loadConfig(config);
  if (VSCP_ERROR_SUCCESS != rv) {
    releaseLogger();
    return rv;
  }

  // The database, in a folder that is made if needed
  std::vector<tableDef> defs;
  for (const tableCfg &t : m_tables) {
    defs.push_back(t.def);
  }
  if (":memory:" != m_dbPath) {
    std::error_code ec;
    std::filesystem::path dir = std::filesystem::path(m_dbPath).parent_path();
    if (!dir.empty() && !std::filesystem::exists(dir, ec)) {
      std::filesystem::create_directories(dir, ec);
      if (ec) {
        spdlog::critical("Can not make the folder '{}' for the database: {}", dir.string(), ec.message());
        releaseLogger();
        return VSCP_ERROR_INIT_FAIL;
      }
    }
  }
  std::string err;
  if (!m_store.open(m_dbPath, defs, err)) {
    spdlog::critical("{}", err);
    releaseLogger();
    return VSCP_ERROR_INIT_FAIL;
  }

  m_api = std::make_unique<CTableApi>(&m_store, [this] { return now(); }, m_bAllowClear);

  if (m_wsCfg.bEnable && !m_ws.start(m_wsCfg, m_api.get(), err)) {
    spdlog::critical("Websocket interface: {}", err);
    m_store.close();
    releaseLogger();
    return VSCP_ERROR_INIT_FAIL;
  }

  m_bQuit = false;
  try {
    m_thread = std::thread(&CTableDrv::worker, this);
  }
  catch (...) {
    spdlog::critical("Unable to start the worker thread.");
    m_ws.stop();
    m_store.close();
    releaseLogger();
    return VSCP_ERROR_INIT_FAIL;
  }

  spdlog::info("Database {}: {} table{}.", m_dbPath, m_tables.size(), (1 == m_tables.size()) ? "" : "s");
  for (const tableCfg &t : m_tables) {
    tableInfo in;
    m_store.info(t.def.name, in);
    std::string kind = (tableKind::DYNAMIC == t.def.kind) ? "dynamic" : ((tableKind::ROLLING == t.def.kind) ? "rolling" : "max");
    std::string what = kind;
    if (t.def.size) {
      what += ", size " + std::to_string(t.def.size);
    }
    if (t.def.maxAge > 0) {
      what += ", max-age " + std::to_string(static_cast<long long>(t.def.maxAge)) + " s";
    }
    spdlog::info("Table '{}' ({}{}): {} value{}.",
                 t.def.name,
                 what,
                 t.bEnable ? "" : ", not enabled",
                 in.count,
                 (1 == in.count) ? "" : "s");
  }
  return VSCP_ERROR_SUCCESS;
}

void
CTableDrv::close(void)
{
  if (!m_thread.joinable()) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(m_mutexHost);
    m_bQuit = true;
  }
  m_cvHost.notify_all();
  m_thread.join();
  m_ws.stop();
  m_store.close();

  spdlog::info("Driver closed.");
  spdlog::default_logger()->flush();
  releaseLogger();
}

uint64_t
CTableDrv::storedCount(void)
{
  std::lock_guard<std::mutex> lock(m_mutexHost);
  uint64_t n = 0;
  for (const tableCfg &t : m_tables) {
    n += t.stored;
  }
  return n;
}

///////////////////////////////////////////////////////////////////////////////
// readTable
//

bool
CTableDrv::readTable(const json &j, tableCfg &t)
{
  if (!j.is_object() || !j.contains("name") || !j["name"].is_string()) {
    spdlog::critical("ReadConfig: every table needs a 'name'.");
    return false;
  }
  t.def.name       = j["name"].get<std::string>();
  std::string what = "table '" + t.def.name + "'";
  if (!CTableStore::validName(t.def.name)) {
    spdlog::critical("ReadConfig: {}: the name can have letters, digits, '_', '-' and '.' (at most 64).", what);
    return false;
  }
  readBool(j, "enable", t.bEnable);
  if (j.contains("description") && j["description"].is_string()) {
    t.def.description = j["description"].get<std::string>();
  }

  std::string kind = (j.contains("type") && j["type"].is_string()) ? j["type"].get<std::string>() : "dynamic";
  if ("dynamic" == kind) {
    t.def.kind = tableKind::DYNAMIC;
  }
  else if (("rolling" == kind) || ("static" == kind)) {
    t.def.kind = tableKind::ROLLING;
  }
  else if ("max" == kind) {
    t.def.kind = tableKind::MAX;
  }
  else {
    spdlog::critical("ReadConfig: {}: 'type' must be dynamic, rolling or max.", what);
    return false;
  }
  double d;
  if (readNumber(j, "size", d)) {
    if (d < 1) {
      spdlog::critical("ReadConfig: {}: 'size' must be at least 1.", what);
      return false;
    }
    t.def.size = static_cast<uint64_t>(d);
  }
  if ((tableKind::DYNAMIC != t.def.kind) && (0 == t.def.size)) {
    spdlog::critical("ReadConfig: {}: a {} table needs a 'size' (the number of values).", what, kind);
    return false;
  }
  if (j.contains("max-age") && (!parseDuration(j["max-age"], t.def.maxAge) || (t.def.maxAge <= 0))) {
    spdlog::critical("ReadConfig: {}: 'max-age' must be a time like \"30d\" or seconds.", what);
    return false;
  }
  if (j.contains("min-interval") && !parseDuration(j["min-interval"], t.minInterval)) {
    spdlog::critical("ReadConfig: {}: 'min-interval' must be a time like \"5m\" or seconds.", what);
    return false;
  }
  readNumber(j, "scale", t.scale);
  readNumber(j, "offset", t.offset);
  readNumber(j, "deadband", t.deadband);
  readBool(j, "only-changes", t.bOnlyChanges);

  if (!j.contains("source") || !j["source"].is_object()) {
    spdlog::critical("ReadConfig: {}: a 'source' is needed, for example {{ \"class\" : 10, \"type\" : 6, "
                     "\"sensor-index\" : 0 }}.",
                     what);
    return false;
  }
  const json &s = j["source"];
  if (!s.contains("type") || !s["type"].is_number_unsigned() || (s["type"].get<unsigned>() > 65535)) {
    spdlog::critical("ReadConfig: {}: 'source' needs a 'type' (the measurement type, 6 is temperature).", what);
    return false;
  }
  t.source.vscpType = static_cast<uint16_t>(s["type"].get<unsigned>());
  if (s.contains("class")) {
    json c = s["class"].is_array() ? s["class"] : json::array({ s["class"] });
    for (const json &x : c) {
      if (!x.is_number_unsigned() || (x.get<unsigned>() > 65535) || !isMeasurementClass(x.get<uint16_t>())) {
        spdlog::critical("ReadConfig: {}: 'class' {} is not a measurement class.", what, x.dump());
        return false;
      }
      t.source.classes.push_back(x.get<uint16_t>());
    }
  }
  if (!readOptInt(s, "sensor-index", 0, 255, t.source.sensorIndex, what) ||
      !readOptInt(s, "unit", 0, 255, t.source.unit, what) || !readOptInt(s, "index", 0, 255, t.source.index, what) ||
      !readOptInt(s, "zone", 0, 255, t.source.zone, what) ||
      !readOptInt(s, "subzone", 0, 255, t.source.subzone, what)) {
    return false;
  }
  if (s.contains("guid")) {
    memset(t.source.guidMask, 0xFF, 16);
    if (!s["guid"].is_string() || !parseGuid(s["guid"].get<std::string>(), t.source.guid) ||
        (s.contains("guid-mask") &&
         (!s["guid-mask"].is_string() || !parseGuid(s["guid-mask"].get<std::string>(), t.source.guidMask)))) {
      spdlog::critical("ReadConfig: {}: 'guid' and 'guid-mask' must be 16 hex bytes (FF:FF:...:01).", what);
      return false;
    }
    t.source.bGuid = true;
  }
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// loadConfig
//

int
CTableDrv::loadConfig(const std::string &config)
{
  json j;
  std::string str = config;
  str.erase(0, str.find_first_not_of(" \t\r\n"));
  if (str.empty()) {
    spdlog::critical("No configuration given.");
    return VSCP_ERROR_PARAMETER;
  }
  try {
    if ('{' == str[0]) {
      j = json::parse(str);
    }
    else {
      std::ifstream in(str);
      if (!in.is_open()) {
        spdlog::critical("Can not open the configuration file '{}'.", str);
        return VSCP_ERROR_PARAMETER;
      }
      in >> j;
    }
  }
  catch (const std::exception &ex) {
    spdlog::critical("Failed to parse the JSON configuration: {}", ex.what());
    return VSCP_ERROR_PARSING;
  }
  if (!j.is_object()) {
    spdlog::critical("The configuration must be a JSON object.");
    return VSCP_ERROR_PARSING;
  }

  if (j.contains("logging") && j["logging"].is_object()) {
    const json &jl = j["logging"];
    readBool(jl, "console-enable-log", m_bConsoleLogEnable);
    if (jl.contains("console-log-level") && jl["console-log-level"].is_string()) {
      m_consoleLogLevel = logLevel(jl["console-log-level"].get<std::string>(), m_consoleLogLevel);
    }
    if (jl.contains("console-pattern") && jl["console-pattern"].is_string()) {
      m_consoleLogPattern = jl["console-pattern"].get<std::string>();
    }
    readBool(jl, "file-enable-log", m_bFileLogEnable);
    if (jl.contains("file-log-level") && jl["file-log-level"].is_string()) {
      m_fileLogLevel = logLevel(jl["file-log-level"].get<std::string>(), m_fileLogLevel);
    }
    if (jl.contains("file-pattern") && jl["file-pattern"].is_string()) {
      m_fileLogPattern = jl["file-pattern"].get<std::string>();
    }
    if (jl.contains("file-path") && jl["file-path"].is_string()) {
      m_fileLogPath = jl["file-path"].get<std::string>();
    }
    double d;
    if (readNumber(jl, "file-max-size", d) && (d > 0)) {
      m_fileLogMaxSize = static_cast<size_t>(d);
    }
    if (readNumber(jl, "file-max-files", d) && (d > 0)) {
      m_fileLogMaxFiles = static_cast<size_t>(d);
    }
  }
  setupLogger();

  readBool(j, "debug", m_bDebug);
  if (m_bDebug) {
    spdlog::default_logger()->set_level(spdlog::level::debug);
  }

  if (j.contains("database")) {
    if (!j["database"].is_string() || j["database"].get<std::string>().empty()) {
      spdlog::critical("ReadConfig: 'database' must be the path of the database file, or \":memory:\".");
      return VSCP_ERROR_PARAMETER;
    }
    m_dbPath = j["database"].get<std::string>();
  }
  if (j.contains("commit-interval") &&
      (!parseDuration(j["commit-interval"], m_commitInterval) || (m_commitInterval > 3600))) {
    spdlog::critical("ReadConfig: 'commit-interval' must be 0-3600 seconds.");
    return VSCP_ERROR_PARAMETER;
  }
  readBool(j, "hlo", m_bHlo);
  readBool(j, "allow-clear", m_bAllowClear);
  double d;
  if (readNumber(j, "max-queue-size", d) && (d >= 1)) {
    m_maxQueueSize = static_cast<size_t>(d);
  }

  if (!j.contains("tables") || !j["tables"].is_array() || j["tables"].empty()) {
    spdlog::critical("ReadConfig: 'tables' is needed: a list of the tables to collect.");
    return VSCP_ERROR_PARAMETER;
  }
  for (const json &jt : j["tables"]) {
    tableCfg t;
    if (!readTable(jt, t)) {
      return VSCP_ERROR_PARAMETER;
    }
    for (const tableCfg &other : m_tables) {
      if (other.def.name == t.def.name) {
        spdlog::critical("ReadConfig: two tables are called '{}'.", t.def.name);
        return VSCP_ERROR_PARAMETER;
      }
    }
    m_tables.push_back(t);
  }

  std::string err;
  if (!m_wsCfg.parse(j, err)) {
    spdlog::critical("ReadConfig: {}", err);
    return VSCP_ERROR_PARAMETER;
  }
  return VSCP_ERROR_SUCCESS;
}

///////////////////////////////////////////////////////////////////////////////
// worker
//

void
CTableDrv::worker(void)
{
  auto lastFlush  = std::chrono::steady_clock::now();
  double lastExpire = 0;
  for (;;) {
    std::deque<hostEvent> events;
    bool bQuit;
    {
      std::unique_lock<std::mutex> lock(m_mutexHost);
      m_cvHost.wait_for(lock, std::chrono::milliseconds(100), [this] { return m_bQuit || !m_hostQueue.empty(); });
      events.swap(m_hostQueue);
      bQuit = m_bQuit;
    }

    for (const hostEvent &ev : events) {
      handleEvent(ev, ev.time);
    }
    double t = now();

    auto n = std::chrono::steady_clock::now();
    if (bQuit || (std::chrono::duration<double>(n - lastFlush).count() >= m_commitInterval)) {
      size_t written = m_store.flush();
      if (written) {
        spdlog::debug("{} values written.", written);
      }
      lastFlush = n;
    }
    if ((t - lastExpire) >= 60) {
      m_store.expire(t);
      lastExpire = t;
    }
    if (m_dropped) {
      spdlog::warn("{} events were dropped: the driver could not keep up.", m_dropped);
      m_dropped = 0;
    }
    if (bQuit) {
      break;
    }
  }
}

///////////////////////////////////////////////////////////////////////////////
// eventFromHost / handleEvent
//

void
CTableDrv::eventFromHost(const vscpEvent *pEvent)
{
  // Only what can concern the driver is queued
  bool bHlo = m_bHlo && (VSCP_CLASS2_HLO == pEvent->vscp_class) && (VSCP2_TYPE_HLO_COMMAND == pEvent->vscp_type);
  if (!bHlo && !isMeasurementClass(pEvent->vscp_class)) {
    return;
  }
  hostEvent ev;
  ev.time      = now(); // When it came, not when the worker gets to it
  ev.vscpClass = pEvent->vscp_class;
  ev.vscpType  = pEvent->vscp_type;
  memcpy(ev.guid, pEvent->GUID, 16);
  if (pEvent->pdata && pEvent->sizeData) {
    ev.data.assign(pEvent->pdata, pEvent->pdata + pEvent->sizeData);
  }
  {
    std::lock_guard<std::mutex> lock(m_mutexHost);
    if (m_hostQueue.size() >= m_maxQueueSize) {
      m_dropped++;
      return;
    }
    m_hostQueue.push_back(std::move(ev));
  }
  m_cvHost.notify_one();
}

void
CTableDrv::handleEvent(const hostEvent &ev, double t)
{
  if ((VSCP_CLASS2_HLO == ev.vscpClass) && (VSCP2_TYPE_HLO_COMMAND == ev.vscpType)) {
    if (m_bHlo) {
      handleHlo(ev, t);
    }
    return;
  }

  measurement m;
  if (!decodeMeasurement(ev.vscpClass, ev.vscpType, ev.data.data(), ev.data.size(), m)) {
    return;
  }
  for (tableCfg &tc : m_tables) {
    if (!tc.bEnable || !tc.source.match(m, ev.guid)) {
      continue;
    }
    double value = m.value * tc.scale + tc.offset;
    if (tc.lastTime >= 0) {
      if ((tc.minInterval > 0) && ((t - tc.lastTime) < tc.minInterval)) {
        continue;
      }
      if (tc.bOnlyChanges && (value == tc.lastValue)) {
        continue;
      }
      if ((tc.deadband > 0) && (std::fabs(value - tc.lastValue) < tc.deadband)) {
        continue;
      }
    }
    if (!m_store.add(tc.def.name, t, value, m.unit)) {
      continue;
    }
    {
      std::lock_guard<std::mutex> lock(m_mutexHost);
      tc.lastTime  = t;
      tc.lastValue = value;
      tc.stored++;
    }
    m_ws.publish(tc.def.name, t, value);
    spdlog::trace("{} = {}", tc.def.name, value);
  }
}

///////////////////////////////////////////////////////////////////////////////
// handleHlo
//
// CLASS2.HLO command: bytes 0-15 the GUID of the driver, byte 16 the type
// (0x20: JSON, not encrypted), then the command. The answer is a CLASS2.HLO
// response to the sender's GUID.
//

void
CTableDrv::handleHlo(const hostEvent &ev, double t)
{
  if ((ev.data.size() < 18) || (0 != memcmp(ev.data.data(), m_guid, 16))) {
    return;
  }
  json reply;
  if (0x20 != ev.data[16]) {
    reply = { { "result", "error" }, { "error", "only unencrypted JSON (type byte 0x20) is understood" } };
  }
  else {
    std::string text(ev.data.begin() + 17, ev.data.end());
    while (!text.empty() && ('\0' == text.back())) {
      text.pop_back();
    }
    try {
      reply = m_api->handle(json::parse(text), HLO_MAX_PAYLOAD);
    }
    catch (const std::exception &ex) {
      reply = { { "result", "error" }, { "error", std::string("bad JSON: ") + ex.what() } };
    }
  }

  std::string out = reply.dump();
  if (out.length() > HLO_MAX_PAYLOAD) {
    json small = { { "result", "error" }, { "error", "the answer is too long: ask for less, or use the websocket" } };
    if (reply.contains("op")) {
      small["op"] = reply["op"];
    }
    out = small.dump();
  }

  vscpEvent *pEvent = new vscpEvent;
  memset(pEvent, 0, sizeof(vscpEvent));
  pEvent->head       = VSCP_PRIORITY_NORMAL;
  pEvent->vscp_class = VSCP_CLASS2_HLO;
  pEvent->vscp_type  = VSCP2_TYPE_HLO_RESPONSE;
  memcpy(pEvent->GUID, m_guid, 16);
  time_t tt = static_cast<time_t>(t);
  struct tm tmv;
#ifdef _WIN32
  gmtime_s(&tmv, &tt);
#else
  gmtime_r(&tt, &tmv);
#endif
  pEvent->year   = static_cast<uint16_t>(tmv.tm_year + 1900);
  pEvent->month  = static_cast<uint8_t>(tmv.tm_mon + 1);
  pEvent->day    = static_cast<uint8_t>(tmv.tm_mday);
  pEvent->hour   = static_cast<uint8_t>(tmv.tm_hour);
  pEvent->minute = static_cast<uint8_t>(tmv.tm_min);
  pEvent->second = static_cast<uint8_t>(tmv.tm_sec);
  pEvent->timestamp = static_cast<uint32_t>(
    std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  pEvent->sizeData = static_cast<uint16_t>(17 + out.length());
  pEvent->pdata    = new uint8_t[pEvent->sizeData];
  memcpy(pEvent->pdata, ev.guid, 16);
  pEvent->pdata[16] = 0x20;
  memcpy(pEvent->pdata + 17, out.data(), out.length());
  spdlog::debug("HLO answer: {}", out);
  addToReceiveQueue(pEvent);
}

///////////////////////////////////////////////////////////////////////////////
// setupLogger
//

void
CTableDrv::setupLogger(void)
{
  std::vector<spdlog::sink_ptr> sinks;

  auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
  console_sink->set_level(m_bConsoleLogEnable ? static_cast<spdlog::level::level_enum>(m_consoleLogLevel)
                                              : spdlog::level::off);
  console_sink->set_pattern(m_consoleLogPattern);
  sinks.push_back(console_sink);

  // The file sink only when it is used: creating it creates the file
  if (m_bFileLogEnable) {
    try {
      auto file_sink =
        std::make_shared<spdlog::sinks::rotating_file_sink_mt>(m_fileLogPath, m_fileLogMaxSize, m_fileLogMaxFiles);
      file_sink->set_level(static_cast<spdlog::level::level_enum>(m_fileLogLevel));
      file_sink->set_pattern(m_fileLogPattern);
      sinks.push_back(file_sink);
    }
    catch (const std::exception &ex) {
      console_sink->set_level(spdlog::level::info);
      fprintf(stderr, "[vscpl2drv-table] Can not open the log file '%s': %s\n", m_fileLogPath.c_str(), ex.what());
    }
  }

  auto logger = std::make_shared<spdlog::async_logger>("logger",
                                                       sinks.begin(),
                                                       sinks.end(),
                                                       spdlog::thread_pool(),
                                                       spdlog::async_overflow_policy::block);
  logger->set_level(spdlog::level::trace);
  spdlog::drop("logger");
  spdlog::register_logger(logger);
  spdlog::set_default_logger(logger);
  spdlog::flush_every(std::chrono::seconds(5));
}

///////////////////////////////////////////////////////////////////////////////
// now
//

double
CTableDrv::now(void)
{
  return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

///////////////////////////////////////////////////////////////////////////////
// addToReceiveQueue / readEvent
//

void
CTableDrv::addToReceiveQueue(vscpEvent *pEvent)
{
  {
    std::lock_guard<std::mutex> lock(m_mutexReceive);
    if (m_receiveQueue.size() >= m_maxQueueSize) {
      spdlog::warn("The queue to the host is full ({} events): an event is dropped.", m_receiveQueue.size());
      delete[] pEvent->pdata;
      delete pEvent;
      return;
    }
    m_receiveQueue.push_back(pEvent);
  }
  m_cvReceive.notify_one();
}

int
CTableDrv::readEvent(vscpEvent *pEvent, unsigned long timeout)
{
  std::unique_lock<std::mutex> lock(m_mutexReceive);
  if (!m_cvReceive.wait_for(lock, std::chrono::milliseconds(timeout), [this] { return !m_receiveQueue.empty(); })) {
    return CANAL_ERROR_TIMEOUT;
  }
  vscpEvent *pLocal = m_receiveQueue.front();
  m_receiveQueue.pop_front();
  lock.unlock();

  // The caller's event gets the data buffer
  *pEvent = *pLocal;
  delete pLocal;
  return CANAL_ERROR_SUCCESS;
}
