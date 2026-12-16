// tablestore.cpp
//
// The tables of the table driver, in one SQLite database.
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

#include <sqlite3.h>

#include "tablestore.h"

// Prepared statement that is finalized when it goes out of scope
class stmt {
public:
  explicit stmt(sqlite3_stmt *p)
    : m_p(p)
  {
  }
  ~stmt()
  {
    if (m_p) {
      sqlite3_finalize(m_p);
    }
  }
  stmt(const stmt &)            = delete;
  stmt &operator=(const stmt &) = delete;
  sqlite3_stmt *get() const { return m_p; }
  operator bool() const { return nullptr != m_p; }

private:
  sqlite3_stmt *m_p;
};

CTableStore::CTableStore() {}

CTableStore::~CTableStore()
{
  close();
}

bool
CTableStore::validName(const std::string &name)
{
  if (name.empty() || name.length() > 64) {
    return false;
  }
  for (char c : name) {
    if (!isalnum(static_cast<unsigned char>(c)) && ('_' != c) && ('-' != c) && ('.' != c)) {
      return false;
    }
  }
  return true;
}

// The SQL name of a table's data: "t_<name>", quoted (the name has no quotes)
std::string
CTableStore::sqlName(const std::string &table) const
{
  return "\"t_" + table + "\"";
}

bool
CTableStore::exec(const std::string &sql)
{
  char *msg = nullptr;
  if (SQLITE_OK != sqlite3_exec(m_db, sql.c_str(), nullptr, nullptr, &msg)) {
    m_lastError = msg ? msg : "SQL error";
    sqlite3_free(msg);
    return false;
  }
  return true;
}

sqlite3_stmt *
CTableStore::prepare(const std::string &sql)
{
  sqlite3_stmt *p = nullptr;
  if (SQLITE_OK != sqlite3_prepare_v2(m_db, sql.c_str(), -1, &p, nullptr)) {
    m_lastError = sqlite3_errmsg(m_db);
    return nullptr;
  }
  return p;
}

bool
CTableStore::open(const std::string &path, const std::vector<tableDef> &defs, std::string &err)
{
  std::lock_guard<std::mutex> lock(m_mutex);

  if (SQLITE_OK != sqlite3_open_v2(path.c_str(),
                                   &m_db,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                                   nullptr)) {
    err = "can not open the database '" + path + "': " + (m_db ? sqlite3_errmsg(m_db) : "out of memory");
    if (m_db) {
      sqlite3_close(m_db);
      m_db = nullptr;
    }
    return false;
  }
  sqlite3_busy_timeout(m_db, 2000);

  // A file database: write-ahead log, so readers do not wait for the writer
  if (":memory:" != path) {
    exec("PRAGMA journal_mode=WAL");
    exec("PRAGMA synchronous=NORMAL");
  }

  if (!exec("CREATE TABLE IF NOT EXISTS vscp_table_info (name TEXT PRIMARY KEY, unit INTEGER)")) {
    err = "can not create the table list: " + m_lastError;
    return false;
  }

  for (const tableDef &def : defs) {
    if (!validName(def.name)) {
      err = "the table name '" + def.name + "' is not allowed (letters, digits, '_', '-' and '.')";
      return false;
    }
    std::string t = sqlName(def.name);
    if (!exec("CREATE TABLE IF NOT EXISTS " + t +
              " (id INTEGER PRIMARY KEY, time REAL NOT NULL, value REAL NOT NULL)") ||
        !exec("CREATE INDEX IF NOT EXISTS \"i_" + def.name + "\" ON " + t + " (time)")) {
      err = "can not create the table '" + def.name + "': " + m_lastError;
      return false;
    }
    tableState st;
    st.def = def;
    stmt s(prepare("SELECT unit FROM vscp_table_info WHERE name = ?"));
    if (s) {
      sqlite3_bind_text(s.get(), 1, def.name.c_str(), -1, SQLITE_TRANSIENT);
      if (SQLITE_ROW == sqlite3_step(s.get())) {
        st.unit = sqlite3_column_int(s.get(), 0);
      }
    }
    m_tables[def.name] = st;
  }
  return true;
}

void
CTableStore::close()
{
  std::lock_guard<std::mutex> lock(m_mutex);
  if (nullptr == m_db) {
    return;
  }
  flushLocked();
  sqlite3_close(m_db);
  m_db = nullptr;
}

bool
CTableStore::hasTable(const std::string &name) const
{
  std::lock_guard<std::mutex> lock(m_mutex);
  return m_tables.count(name) > 0;
}

std::vector<std::string>
CTableStore::tableNames() const
{
  std::lock_guard<std::mutex> lock(m_mutex);
  std::vector<std::string> names;
  for (auto &it : m_tables) {
    names.push_back(it.first);
  }
  return names;
}

bool
CTableStore::add(const std::string &table, double time, double value, int unit)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  auto it = m_tables.find(table);
  if (it == m_tables.end()) {
    return false;
  }
  // Times are kept to the millisecond, the same as they are shown
  it->second.pending.push_back({ std::round(time * 1000.0) / 1000.0, value });
  if (unit >= 0) {
    it->second.unit = unit;
  }
  m_pending++;
  return true;
}

size_t
CTableStore::pending()
{
  std::lock_guard<std::mutex> lock(m_mutex);
  return m_pending;
}

size_t
CTableStore::flush()
{
  std::lock_guard<std::mutex> lock(m_mutex);
  size_t n = m_pending;
  return flushLocked() ? n : 0;
}

bool
CTableStore::flushLocked()
{
  if ((0 == m_pending) || (nullptr == m_db)) {
    return true;
  }

  bool bOk = exec("BEGIN");
  for (auto &it : m_tables) {
    tableState &st = it.second;
    if (st.pending.empty()) {
      continue;
    }
    std::string t = sqlName(st.def.name);

    uint64_t count = 0;
    if (tableKind::MAX == st.def.kind) {
      stmt c(prepare("SELECT count(*) FROM " + t));
      if (c && (SQLITE_ROW == sqlite3_step(c.get()))) {
        count = static_cast<uint64_t>(sqlite3_column_int64(c.get(), 0));
      }
    }

    stmt ins(prepare("INSERT INTO " + t + " (time, value) VALUES (?, ?)"));
    if (!ins) {
      bOk = false;
      continue;
    }
    for (const pendingRow &r : st.pending) {
      if ((tableKind::MAX == st.def.kind) && (st.def.size > 0) && (count >= st.def.size)) {
        exec("DELETE FROM " + t); // Full: start over
        count = 0;
      }
      sqlite3_bind_double(ins.get(), 1, r.time);
      sqlite3_bind_double(ins.get(), 2, r.value);
      if (SQLITE_DONE != sqlite3_step(ins.get())) {
        m_lastError = sqlite3_errmsg(m_db);
        bOk         = false;
      }
      sqlite3_reset(ins.get());
      count++;
    }

    // Rolling: keep the newest 'size' values (ids grow with each insert)
    if ((tableKind::ROLLING == st.def.kind) && (st.def.size > 0)) {
      sqlite3_int64 lastId = sqlite3_last_insert_rowid(m_db);
      stmt del(prepare("DELETE FROM " + t + " WHERE id <= ?"));
      if (del) {
        sqlite3_bind_int64(del.get(), 1, lastId - static_cast<sqlite3_int64>(st.def.size));
        sqlite3_step(del.get());
      }
    }

    if (st.unit >= 0) {
      stmt u(prepare("INSERT OR REPLACE INTO vscp_table_info (name, unit) VALUES (?, ?)"));
      if (u) {
        sqlite3_bind_text(u.get(), 1, st.def.name.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(u.get(), 2, st.unit);
        sqlite3_step(u.get());
      }
    }
    st.pending.clear();
  }
  bOk &= exec("COMMIT");
  m_pending = 0;
  return bOk;
}

void
CTableStore::expire(double now)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  if (nullptr == m_db) {
    return;
  }
  for (auto &it : m_tables) {
    if (it.second.def.maxAge > 0) {
      stmt del(prepare("DELETE FROM " + sqlName(it.first) + " WHERE time < ?"));
      if (del) {
        sqlite3_bind_double(del.get(), 1, now - it.second.def.maxAge);
        sqlite3_step(del.get());
      }
    }
  }
}

bool
CTableStore::info(const std::string &table, tableInfo &info)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  auto it = m_tables.find(table);
  if ((it == m_tables.end()) || (nullptr == m_db)) {
    m_lastError = "no table '" + table + "'";
    return false;
  }
  flushLocked();
  info      = tableInfo{};
  info.def  = it->second.def;
  info.unit = it->second.unit;
  std::string t = sqlName(table);
  stmt s(prepare("SELECT count(*), min(time), max(time) FROM " + t));
  if (s && (SQLITE_ROW == sqlite3_step(s.get()))) {
    info.count = static_cast<uint64_t>(sqlite3_column_int64(s.get(), 0));
    info.first = sqlite3_column_double(s.get(), 1);
    info.last  = sqlite3_column_double(s.get(), 2);
  }
  stmt l(prepare("SELECT value FROM " + t + " ORDER BY time DESC, id DESC LIMIT 1"));
  if (l && (SQLITE_ROW == sqlite3_step(l.get()))) {
    info.lastValue = sqlite3_column_double(l.get(), 0);
  }
  return true;
}

bool
CTableStore::range(const std::string &table,
                   double from,
                   double to,
                   size_t limit,
                   bool bDescending,
                   std::vector<tableRow> &rows,
                   int64_t after)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  rows.clear();
  if (!m_tables.count(table) || (nullptr == m_db)) {
    m_lastError = "no table '" + table + "'";
    return false;
  }
  flushLocked();
  // A paged answer goes on after the last row it gave: (time, id) is the key
  std::string where = "time >= ?1 AND time <= ?2";
  if (after >= 0) {
    where += bDescending ? " AND (time < ?2 OR id < ?3)" : " AND (time > ?1 OR id > ?3)";
  }
  std::string sql = "SELECT time, value, id FROM " + sqlName(table) + " WHERE " + where + " ORDER BY time " +
                    (bDescending ? "DESC, id DESC" : "ASC, id ASC");
  if (limit) {
    sql += " LIMIT " + std::to_string(limit);
  }
  stmt s(prepare(sql));
  if (!s) {
    return false;
  }
  sqlite3_bind_double(s.get(), 1, from);
  sqlite3_bind_double(s.get(), 2, to);
  if (after >= 0) {
    sqlite3_bind_int64(s.get(), 3, after);
  }
  while (SQLITE_ROW == sqlite3_step(s.get())) {
    rows.push_back({ sqlite3_column_double(s.get(), 0), sqlite3_column_double(s.get(), 1), sqlite3_column_int64(s.get(), 2) });
  }
  return true;
}

// Quantile with linear interpolation between the values around it
static double
quantile(const std::vector<double> &sorted, double q)
{
  if (sorted.empty()) {
    return 0;
  }
  double pos = q * static_cast<double>(sorted.size() - 1);
  size_t lo  = static_cast<size_t>(std::floor(pos));
  size_t hi  = std::min(lo + 1, sorted.size() - 1);
  return sorted[lo] + (sorted[hi] - sorted[lo]) * (pos - static_cast<double>(lo));
}

bool
CTableStore::stats(const std::string &table, double from, double to, tableStats &st)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  st = tableStats{};
  if (!m_tables.count(table) || (nullptr == m_db)) {
    m_lastError = "no table '" + table + "'";
    return false;
  }
  flushLocked();
  std::string t = sqlName(table);

  // Values in time order: first, last, and (sorted) the rest
  stmt s(prepare("SELECT time, value FROM " + t + " WHERE time >= ? AND time <= ? ORDER BY time, id"));
  if (!s) {
    return false;
  }
  sqlite3_bind_double(s.get(), 1, from);
  sqlite3_bind_double(s.get(), 2, to);
  std::vector<double> values;
  double mean = 0, m2 = 0; // Welford
  while (SQLITE_ROW == sqlite3_step(s.get())) {
    double time  = sqlite3_column_double(s.get(), 0);
    double value = sqlite3_column_double(s.get(), 1);
    if (values.empty()) {
      st.first = st.min = st.max = value;
      st.firstTime = st.minTime = st.maxTime = time;
    }
    if (value < st.min) {
      st.min     = value;
      st.minTime = time;
    }
    if (value > st.max) {
      st.max     = value;
      st.maxTime = time;
    }
    st.last     = value;
    st.lastTime = time;
    st.sum += value;
    values.push_back(value);
    double delta = value - mean;
    mean += delta / static_cast<double>(values.size());
    m2 += delta * (value - mean);
  }
  st.count = values.size();
  if (values.empty()) {
    return true;
  }
  st.mean = mean;
  if (values.size() > 1) {
    st.variance = m2 / static_cast<double>(values.size() - 1); // Sample variance
    st.stdev    = std::sqrt(st.variance);
  }
  std::sort(values.begin(), values.end());
  st.median        = quantile(values, 0.5);
  st.lowerQuartile = quantile(values, 0.25);
  st.upperQuartile = quantile(values, 0.75);
  return true;
}

bool
CTableStore::buckets(const std::string &table,
                     double from,
                     double to,
                     double interval,
                     const std::string &function,
                     std::vector<tableRow> &rows)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  rows.clear();
  if (!m_tables.count(table) || (nullptr == m_db)) {
    m_lastError = "no table '" + table + "'";
    return false;
  }
  if (interval <= 0) {
    m_lastError = "the interval must be above zero";
    return false;
  }
  std::string expr;
  if ("mean" == function || "avg" == function) {
    expr = "avg(value)";
  }
  else if ("min" == function || "max" == function || "sum" == function || "count" == function) {
    expr = function + "(value)";
  }
  else if ("first" == function) {
    expr = "value, min(time)"; // SQLite: the value of the row with the lowest time
  }
  else if ("last" == function) {
    expr = "value, max(time)";
  }
  else {
    m_lastError = "unknown function '" + function + "' (mean, min, max, sum, count, first, last)";
    return false;
  }
  flushLocked();
  stmt s(prepare("SELECT CAST((time - ?1) / ?3 AS INTEGER) AS b, " + expr + " FROM " + sqlName(table) +
                 " WHERE time >= ?1 AND time <= ?2 GROUP BY b ORDER BY b"));
  if (!s) {
    return false;
  }
  sqlite3_bind_double(s.get(), 1, from);
  sqlite3_bind_double(s.get(), 2, to);
  sqlite3_bind_double(s.get(), 3, interval);
  while (SQLITE_ROW == sqlite3_step(s.get())) {
    double start = from + static_cast<double>(sqlite3_column_int64(s.get(), 0)) * interval;
    rows.push_back({ start, sqlite3_column_double(s.get(), 1) });
  }
  return true;
}

bool
CTableStore::clear(const std::string &table, double from, double to, uint64_t &removed)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  removed = 0;
  if (!m_tables.count(table) || (nullptr == m_db)) {
    m_lastError = "no table '" + table + "'";
    return false;
  }
  flushLocked();
  stmt s(prepare("DELETE FROM " + sqlName(table) + " WHERE time >= ? AND time <= ?"));
  if (!s) {
    return false;
  }
  sqlite3_bind_double(s.get(), 1, from);
  sqlite3_bind_double(s.get(), 2, to);
  if (SQLITE_DONE != sqlite3_step(s.get())) {
    m_lastError = sqlite3_errmsg(m_db);
    return false;
  }
  removed = static_cast<uint64_t>(sqlite3_changes(m_db));
  return true;
}

bool
CTableStore::clearAll(const std::string &table, uint64_t &removed)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  removed = 0;
  auto it = m_tables.find(table);
  if ((it == m_tables.end()) || (nullptr == m_db)) {
    m_lastError = "no table '" + table + "'";
    return false;
  }
  m_pending -= it->second.pending.size();
  it->second.pending.clear();
  if (!exec("DELETE FROM " + sqlName(table))) {
    return false;
  }
  removed = static_cast<uint64_t>(sqlite3_changes(m_db));
  return true;
}
