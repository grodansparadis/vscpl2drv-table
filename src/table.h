// table.h
//
// The table driver: stores the values of measurement events in tables and
// answers questions about them (HLO commands, and an optional websocket).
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

#ifndef VSCPL2DRV_TABLE_TABLE_H
#define VSCPL2DRV_TABLE_TABLE_H

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>
#include <vscp.h>

#include "api.h"
#include "measurement.h"
#include "tablestore.h"
#include "wsserver.h"

#define TABLE_MAX_QUEUE 32000

// Most bytes of JSON in an HLO answer (512 data bytes - GUID - type byte)
#define HLO_MAX_PAYLOAD 495

/// Which events go into a table
struct sourceFilter {
  std::vector<uint16_t> classes; ///< Empty: any measurement class (type is the measurement type)
  uint16_t vscpType = 0;
  bool bGuid        = false;
  uint8_t guid[16];
  uint8_t guidMask[16];
  int sensorIndex = -1; ///< -1: any
  int unit        = -1;
  int index       = -1;
  int zone        = -1;
  int subzone     = -1;

  bool match(const measurement &m, const uint8_t *eventGuid) const;
};

/// A table with its source and filters
struct tableCfg {
  tableDef def;
  bool bEnable = true;
  sourceFilter source;
  double scale       = 1;
  double offset      = 0;
  double minInterval = 0; ///< Seconds between stored values (0: all)
  double deadband    = 0; ///< Store only if the value changed more than this
  bool bOnlyChanges  = false;

  // State
  double lastTime  = -1;
  double lastValue = 0;
  uint64_t stored  = 0;
};

/// An event from the host, waiting for the worker
struct hostEvent {
  double time;
  uint16_t vscpClass;
  uint16_t vscpType;
  uint8_t guid[16];
  std::vector<uint8_t> data;
};

class CTableDrv {

public:
  CTableDrv(void);
  ~CTableDrv(void);

  /*!
    Read the configuration and start
    @param config Path to the JSON configuration, or the JSON itself
    @param pguid The driver's GUID (16 bytes) or nullptr
    @return VSCP_ERROR_SUCCESS or an error code
  */
  int open(const std::string &config, const uint8_t *pguid);

  /// Stop, write what is waiting and close the database
  void close(void);

  /// An event from the host (VSCPWrite)
  void eventFromHost(const vscpEvent *pEvent);

  /// An event to the host (VSCPRead): CANAL_ERROR_SUCCESS or CANAL_ERROR_TIMEOUT
  int readEvent(vscpEvent *pEvent, unsigned long timeout);

  /// Values stored since start, per table (for tests and HLO)
  uint64_t storedCount(void);

private:
  int loadConfig(const std::string &config);
  bool readTable(const nlohmann::json &j, tableCfg &t);
  void setupLogger(void);
  double now(void);
  void worker(void);
  void handleEvent(const hostEvent &ev, double t);
  void handleHlo(const hostEvent &ev, double t);
  void addToReceiveQueue(vscpEvent *pEvent);

  // Configuration
  bool m_bDebug;
  std::string m_dbPath;
  double m_commitInterval;
  bool m_bHlo;
  bool m_bAllowClear;
  size_t m_maxQueueSize;
  std::vector<tableCfg> m_tables;
  wsConfig m_wsCfg;

  // Logging
  bool m_bConsoleLogEnable;
  int m_consoleLogLevel;
  std::string m_consoleLogPattern;
  bool m_bFileLogEnable;
  int m_fileLogLevel;
  std::string m_fileLogPattern;
  std::string m_fileLogPath;
  size_t m_fileLogMaxSize;
  size_t m_fileLogMaxFiles;

  uint8_t m_guid[16];

  CTableStore m_store;
  std::unique_ptr<CTableApi> m_api;
  CWsServer m_ws;

  // Worker
  std::thread m_thread;
  std::mutex m_mutexHost;
  std::condition_variable m_cvHost;
  std::deque<hostEvent> m_hostQueue;
  bool m_bQuit;
  uint64_t m_dropped;

  // Events to the host (HLO answers)
  std::mutex m_mutexReceive;
  std::condition_variable m_cvReceive;
  std::deque<vscpEvent *> m_receiveQueue;
};

#endif
