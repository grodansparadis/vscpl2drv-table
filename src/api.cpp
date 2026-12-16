// api.cpp
//
// The commands of the table driver (JSON in, JSON out).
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

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "api.h"

using json = nlohmann::json;

// Days from 1970-01-01 to a date (proleptic Gregorian)
static long
daysFromCivil(int y, int m, int d)
{
  y -= (m <= 2) ? 1 : 0;
  long era      = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe  = static_cast<unsigned>(y - era * 400);
  unsigned doy  = (153 * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2) / 5 + static_cast<unsigned>(d) - 1;
  unsigned doe  = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<long>(doe) - 719468;
}

bool
parseDuration(const json &j, double &seconds)
{
  if (j.is_number()) {
    seconds = j.get<double>();
    return seconds >= 0;
  }
  if (!j.is_string()) {
    return false;
  }
  std::string s = j.get<std::string>();
  if (s.empty()) {
    return false;
  }
  double total = 0;
  size_t i     = 0;
  while (i < s.length()) {
    size_t start = i;
    while ((i < s.length()) && (isdigit(static_cast<unsigned char>(s[i])) || ('.' == s[i]))) {
      i++;
    }
    if ((start == i) || (i >= s.length())) {
      return false;
    }
    double v = atof(s.substr(start, i - start).c_str());
    switch (s[i]) {
      case 's': total += v; break;
      case 'm': total += v * 60; break;
      case 'h': total += v * 3600; break;
      case 'd': total += v * 86400; break;
      case 'w': total += v * 7 * 86400; break;
      default: return false;
    }
    i++;
  }
  seconds = total;
  return true;
}

bool
parseTimeArg(const json &j, double now, double &t)
{
  if (j.is_number()) {
    t = j.get<double>();
    return true;
  }
  if (!j.is_string()) {
    return false;
  }
  std::string s = j.get<std::string>();
  if ("now" == s) {
    t = now;
    return true;
  }
  if (!s.empty() && (('-' == s[0]) || ('+' == s[0]))) {
    double d;
    if (!parseDuration(json(s.substr(1)), d)) {
      return false;
    }
    t = now + (('-' == s[0]) ? -d : d);
    return true;
  }

  int y = 0, mo = 0, d = 0, h = 0, mi = 0;
  double sec = 0;
  char sep   = 0;
  int n      = sscanf(s.c_str(), "%d-%d-%d%c%d:%d:%lf", &y, &mo, &d, &sep, &h, &mi, &sec);
  if ((n != 3) && (n < 6)) {
    return false;
  }
  if ((n > 3) && ('T' != sep) && (' ' != sep)) {
    return false;
  }
  if ((mo < 1) || (mo > 12) || (d < 1) || (d > 31) || (h < 0) || (h > 23) || (mi < 0) || (mi > 59) || (sec < 0) ||
      (sec >= 61)) {
    return false;
  }
  if (!s.empty() && (('Z' == s.back()) || ('z' == s.back()))) {
    t = static_cast<double>(daysFromCivil(y, mo, d)) * 86400.0 + h * 3600.0 + mi * 60.0 + sec;
    return true;
  }
  struct tm tmv;
  memset(&tmv, 0, sizeof(tmv));
  tmv.tm_year  = y - 1900;
  tmv.tm_mon   = mo - 1;
  tmv.tm_mday  = d;
  tmv.tm_hour  = h;
  tmv.tm_min   = mi;
  tmv.tm_sec   = static_cast<int>(sec);
  tmv.tm_isdst = -1;
  time_t tt    = mktime(&tmv);
  if (static_cast<time_t>(-1) == tt) {
    return false;
  }
  t = static_cast<double>(tt) + (sec - std::floor(sec));
  return true;
}

std::string
isoTime(double t)
{
  time_t tt = static_cast<time_t>(std::floor(t));
  int ms    = static_cast<int>(std::lround((t - std::floor(t)) * 1000.0));
  if (ms >= 1000) {
    tt++;
    ms -= 1000;
  }
  struct tm tmv;
#ifdef _WIN32
  gmtime_s(&tmv, &tt);
#else
  gmtime_r(&tt, &tmv);
#endif
  char buf[40];
  if (ms) {
    snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tmv.tm_year + 1900, tmv.tm_mon + 1,
             tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ms);
  }
  else {
    snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
             tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
  }
  return buf;
}

// Times to the millisecond, values to 12 significant digits: shorter JSON
static double
roundTime(double t)
{
  return std::round(t * 1000.0) / 1000.0;
}

static double
roundValue(double v)
{
  if ((0 == v) || !std::isfinite(v)) {
    return v;
  }
  char buf[32];
  snprintf(buf, sizeof(buf), "%.12g", v);
  return atof(buf);
}

static const char *
kindName(tableKind k)
{
  switch (k) {
    case tableKind::ROLLING: return "rolling";
    case tableKind::MAX: return "max";
    default: return "dynamic";
  }
}

CTableApi::CTableApi(CTableStore *store, std::function<double()> now, bool bAllowClear)
  : m_store(store)
  , m_now(std::move(now))
  , m_bAllowClear(bAllowClear)
{
}

json
CTableApi::rowsJson(const std::vector<tableRow> &rows, bool bIso) const
{
  json a = json::array();
  for (const tableRow &r : rows) {
    a.push_back(json::array({ bIso ? json(isoTime(r.time)) : json(roundTime(r.time)), roundValue(r.value) }));
  }
  return a;
}

// Leave rows out from the end until the answer fits
void
CTableApi::fit(json &r, size_t maxBytes, bool bDescending, const std::vector<tableRow> *pRows) const
{
  const char *key = r.contains("rows") ? "rows" : "tables";
  if ((0 == maxBytes) || !r.contains(key) || (r.dump().length() <= maxBytes)) {
    return;
  }
  bool bRows = ("rows" == std::string(key));
  json &rows = r[key];
  size_t lo = 0, hi = rows.size(); // Largest count that fits
  json all  = rows;
  while (lo < hi) {
    size_t mid = (lo + hi + 1) / 2;
    json part  = json::array();
    for (size_t i = 0; i < mid; i++) {
      part.push_back(all[i]);
    }
    rows = part;
    r["truncated"] = true;
    if (bRows) {
      // Room for the continuation: as long as a real one
      r["next-from"]  = 1999999999.999;
      r["next-after"] = 999999999999LL;
    }
    if (r.dump().length() <= maxBytes) {
      lo = mid;
    }
    else {
      hi = mid - 1;
    }
  }
  json part = json::array();
  for (size_t i = 0; i < lo; i++) {
    part.push_back(all[i]);
  }
  rows = part;
  r.erase("next-from");
  r.erase("next-after");
  r["truncated"] = true;
  if (bRows && (lo > 0) && pRows && (lo <= pRows->size())) {
    // Go on after (or before) the last row sent: its time and id
    const tableRow &last = (*pRows)[lo - 1];
    if (r.contains("interval") && r["interval"].is_number()) {
      // Intervals: go on with the next one
      r["next-from"] = last.time + r["interval"].get<double>();
    }
    else {
      r[bDescending ? "next-to" : "next-from"] = last.time;
      r["next-after"]                          = last.id;
    }
  }
}

json
CTableApi::handle(const json &cmd, size_t maxBytes) const
{
  json r;
  std::string op = (cmd.is_object() && cmd.contains("op") && cmd["op"].is_string()) ? cmd["op"].get<std::string>() : "";
  r["op"]     = op;
  r["result"] = "ok";
  auto error  = [&r](const std::string &msg) {
    r["result"] = "error";
    r["error"]  = msg;
    return r;
  };
  if (op.empty()) {
    return error("no 'op': try {\"op\":\"help\"}");
  }
  if ("help" == op) {
    r["ops"] = { "list", "info", "get", "last", "stats", "buckets", "clear" };
    return r;
  }
  if ("list" == op) {
    json a       = json::array();
    bool bDetail = cmd.contains("details") && cmd["details"].is_boolean() && cmd["details"].get<bool>();
    for (const std::string &name : m_store->tableNames()) {
      if (!bDetail) {
        a.push_back(name);
        continue;
      }
      tableInfo in;
      if (m_store->info(name, in)) {
        json t = { { "name", name }, { "type", kindName(in.def.kind) }, { "count", in.count } };
        if (in.count) {
          t["last"]       = roundTime(in.last);
          t["last-value"] = roundValue(in.lastValue);
        }
        a.push_back(t);
      }
    }
    r["tables"] = a;
    fit(r, maxBytes, false);
    return r;
  }

  // The rest work on one table
  if (!cmd.contains("table") || !cmd["table"].is_string()) {
    return error("'table' is needed");
  }
  std::string table = cmd["table"].get<std::string>();
  if (!m_store->hasTable(table)) {
    return error("no table '" + table + "'");
  }
  r["table"] = table;
  double now = m_now();
  bool bIso  = cmd.contains("time-format") && cmd["time-format"].is_string() && ("iso" == cmd["time-format"].get<std::string>());

  if ("info" == op) {
    tableInfo in;
    if (!m_store->info(table, in)) {
      return error(m_store->lastError());
    }
    r["type"]        = kindName(in.def.kind);
    r["description"] = in.def.description;
    r["count"]       = in.count;
    if (in.def.size) {
      r["size"] = in.def.size;
    }
    if (in.def.maxAge > 0) {
      r["max-age"] = in.def.maxAge;
    }
    if (in.unit >= 0) {
      r["unit"] = in.unit;
    }
    if (in.count) {
      r["first"]      = bIso ? json(isoTime(in.first)) : json(roundTime(in.first));
      r["last"]       = bIso ? json(isoTime(in.last)) : json(roundTime(in.last));
      r["last-value"] = roundValue(in.lastValue);
    }
    return r;
  }

  // A time range: default the last 24 hours
  double from = now - 86400, to = now + 1; // A second more: times are rounded to ms
  if (cmd.contains("from") && !parseTimeArg(cmd["from"], now, from)) {
    return error("'from' is not a time (Unix time, \"-1h\", \"2026-12-16T10:00:00Z\", \"2026-12-16 10:00\")");
  }
  if (cmd.contains("to") && !parseTimeArg(cmd["to"], now, to)) {
    return error("'to' is not a time");
  }

  if ("last" == op) {
    size_t count = 1;
    if (cmd.contains("count")) {
      if (!cmd["count"].is_number_integer() || (cmd["count"].get<long long>() < 1)) {
        return error("'count' must be a number above zero");
      }
      count = cmd["count"].get<size_t>();
    }
    std::vector<tableRow> rows;
    if (!m_store->range(table, -1e18, 1e18, count, true, rows)) {
      return error(m_store->lastError());
    }
    r["rows"] = rowsJson(rows, bIso);
    fit(r, maxBytes, true, &rows);
    return r;
  }

  if ("get" == op) {
    size_t limit = 0;
    if (cmd.contains("limit")) {
      if (!cmd["limit"].is_number_integer() || (cmd["limit"].get<long long>() < 0)) {
        return error("'limit' must be a number");
      }
      limit = cmd["limit"].get<size_t>();
    }
    bool bDesc = cmd.contains("order") && cmd["order"].is_string() && ("desc" == cmd["order"].get<std::string>());
    int64_t after = -1;
    if (cmd.contains("after")) {
      if (!cmd["after"].is_number_integer() || (cmd["after"].get<long long>() < 0)) {
        return error("'after' must be the 'next-after' of the answer before");
      }
      after = cmd["after"].get<int64_t>();
    }
    std::vector<tableRow> rows;
    if (!m_store->range(table, from, to, limit, bDesc, rows, after)) {
      return error(m_store->lastError());
    }
    r["rows"] = rowsJson(rows, bIso);
    fit(r, maxBytes, bDesc, &rows);
    return r;
  }

  if ("stats" == op) {
    tableStats st;
    if (!m_store->stats(table, from, to, st)) {
      return error(m_store->lastError());
    }
    r["count"] = st.count;
    if (st.count) {
      auto tm = [bIso](double t) { return bIso ? json(isoTime(t)) : json(roundTime(t)); };
      r["min"]            = roundValue(st.min);
      r["min-time"]       = tm(st.minTime);
      r["max"]            = roundValue(st.max);
      r["max-time"]       = tm(st.maxTime);
      r["mean"]           = roundValue(st.mean);
      r["median"]         = roundValue(st.median);
      r["sum"]            = roundValue(st.sum);
      r["stdev"]          = roundValue(st.stdev);
      r["variance"]       = roundValue(st.variance);
      r["lower-quartile"] = roundValue(st.lowerQuartile);
      r["upper-quartile"] = roundValue(st.upperQuartile);
      r["first"]          = roundValue(st.first);
      r["first-time"]     = tm(st.firstTime);
      r["last"]           = roundValue(st.last);
      r["last-time"]      = tm(st.lastTime);
    }
    return r;
  }

  if ("buckets" == op) {
    double interval = 3600;
    if (cmd.contains("interval") && (!parseDuration(cmd["interval"], interval) || (interval <= 0))) {
      return error("'interval' must be a time like 3600, \"15m\" or \"1h\"");
    }
    std::string function = (cmd.contains("function") && cmd["function"].is_string()) ? cmd["function"].get<std::string>() : "mean";
    // Intervals that start on whole multiples of the interval (UTC): whole hours, UTC days
    if (cmd.contains("align") && cmd["align"].is_boolean() && cmd["align"].get<bool>()) {
      from = std::floor(from / interval) * interval;
    }
    std::vector<tableRow> rows;
    if (!m_store->buckets(table, from, to, interval, function, rows)) {
      return error(m_store->lastError());
    }
    r["interval"] = interval;
    r["function"] = function;
    r["rows"]     = rowsJson(rows, bIso);
    fit(r, maxBytes, false, &rows);
    return r;
  }

  if ("clear" == op) {
    if (!m_bAllowClear) {
      return error("clearing tables is not allowed (\"allow-clear\" in the configuration)");
    }
    uint64_t removed = 0;
    bool bOk         = (cmd.contains("from") || cmd.contains("to")) ? m_store->clear(table, from, to, removed)
                                                                    : m_store->clearAll(table, removed);
    if (!bOk) {
      return error(m_store->lastError());
    }
    r["removed"] = removed;
    return r;
  }

  return error("unknown op '" + op + "': try {\"op\":\"help\"}");
}
