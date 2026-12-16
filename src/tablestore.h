// tablestore.h
//
// The tables of the table driver, in one SQLite database. Values are
// collected in memory and written in one transaction at a time, so storing
// a value costs microseconds.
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

#ifndef VSCPL2DRV_TABLE_TABLESTORE_H
#define VSCPL2DRV_TABLE_TABLESTORE_H

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

/// How a table grows
enum class tableKind {
  DYNAMIC, ///< Every value is kept (or those newer than max-age)
  ROLLING, ///< The newest 'size' values: the oldest goes when a new comes ("static" in the old daemon)
  MAX      ///< Grows to 'size' values, then is emptied and starts over
};

/// The settings of a table
struct tableDef {
  std::string name;
  tableKind kind = tableKind::DYNAMIC;
  std::string description;
  uint64_t size  = 0; ///< ROLLING and MAX: number of values
  double maxAge  = 0; ///< Seconds; older values are removed (0: kept)
};

/// What the store knows about a table
struct tableInfo {
  tableDef def;
  uint64_t count = 0;
  double first   = 0; ///< Time of the oldest value (0 if none)
  double last    = 0; ///< Time of the newest value (0 if none)
  double lastValue = 0;
  int unit         = -1; ///< Unit of the latest value (-1 unknown)
};

/// Statistics over a range
struct tableStats {
  uint64_t count = 0;
  double min = 0, max = 0, minTime = 0, maxTime = 0;
  double sum = 0, mean = 0, median = 0, stdev = 0, variance = 0;
  double lowerQuartile = 0, upperQuartile = 0;
  double first = 0, firstTime = 0, last = 0, lastTime = 0;
};

/// A value with its time
struct tableRow {
  double time;
  double value;
  int64_t id = 0; ///< The row id (set by range)
};

class CTableStore {

public:
  CTableStore();
  ~CTableStore();

  CTableStore(const CTableStore &)            = delete;
  CTableStore &operator=(const CTableStore &) = delete;

  /*!
    Open (or create) the database and make the tables
    @param path File, or ":memory:"
    @param defs The tables
    @param err Set to a description on failure
    @return true on success
  */
  bool open(const std::string &path, const std::vector<tableDef> &defs, std::string &err);

  /// Write what is waiting and close the database
  void close();

  /*!
    Add a value (kept in memory until flush)
    @return false if there is no such table
  */
  bool add(const std::string &table, double time, double value, int unit = -1);

  /*!
    Write the waiting values in one transaction, apply ROLLING/MAX limits
    @return Number of values written
  */
  size_t flush();

  /// Remove values older than each table's max-age
  void expire(double now);

  /// Number of values waiting to be written
  size_t pending();

  bool hasTable(const std::string &name) const;
  std::vector<std::string> tableNames() const;

  /// Information about a table
  bool info(const std::string &table, tableInfo &info);

  /*!
    Values in a range
    @param from Start time (inclusive)
    @param to End time (inclusive)
    @param limit At most this many (0: all)
    @param bDescending Newest first
    @param rows Set to the values
    @param after Continue a paged answer: at the start time (end time when
           descending) only rows after (before) this id. -1: all.
  */
  bool range(const std::string &table,
             double from,
             double to,
             size_t limit,
             bool bDescending,
             std::vector<tableRow> &rows,
             int64_t after = -1);

  /// Statistics over a range
  bool stats(const std::string &table, double from, double to, tableStats &st);

  /*!
    Values in buckets of a time interval, for charts
    @param function "mean", "min", "max", "sum", "count", "first" or "last"
    @param rows Set to one row per bucket that has values: bucket start, result
  */
  bool buckets(const std::string &table, double from, double to, double interval, const std::string &function,
               std::vector<tableRow> &rows);

  /// Remove values in a range (all if from > to is not given: use clearAll)
  bool clear(const std::string &table, double from, double to, uint64_t &removed);

  /// Remove all values
  bool clearAll(const std::string &table, uint64_t &removed);

  /// The last error message
  std::string lastError() const { return m_lastError; }

  /// Is the name allowed for a table (letters, digits, '_', '-', '.', 1-64 characters)
  static bool validName(const std::string &name);

private:
  bool exec(const std::string &sql);
  sqlite3_stmt *prepare(const std::string &sql);
  std::string sqlName(const std::string &table) const;
  bool flushLocked();

  struct pendingRow {
    double time;
    double value;
  };

  struct tableState {
    tableDef def;
    std::vector<pendingRow> pending;
    int unit = -1;
  };

  mutable std::mutex m_mutex;
  sqlite3 *m_db = nullptr;
  std::map<std::string, tableState> m_tables;
  size_t m_pending = 0;
  std::string m_lastError;
};

#endif
