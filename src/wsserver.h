// wsserver.h
//
// Optional websocket interface of the table driver: clients run the same
// JSON commands as over HLO, without the size limit, and can subscribe to
// get new values pushed as they are stored.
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

#ifndef VSCPL2DRV_TABLE_WSSERVER_H
#define VSCPL2DRV_TABLE_WSSERVER_H

#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

#include "api.h"

struct mg_mgr;

/// The "websocket" block of the configuration
struct wsConfig {
  bool bEnable     = false;
  std::string url  = "ws://127.0.0.1:8886"; ///< ws:// or wss:// listen URL
  std::string path = "/tables";             ///< Path clients connect to
  std::string token;                        ///< Required from clients if set
  std::string certificatePath;              ///< wss: PEM certificate
  std::string keyPath;                      ///< wss: PEM private key

  /// Read the "websocket" block; false with err set if it is wrong
  bool parse(const nlohmann::json &config, std::string &err);
};

class CWsServer {

public:
  CWsServer() = default;
  ~CWsServer();

  CWsServer(const CWsServer &)            = delete;
  CWsServer &operator=(const CWsServer &) = delete;

  /*!
    Start listening, in a thread of its own
    @return false with err set on failure
  */
  bool start(const wsConfig &cfg, const CTableApi *api, std::string &err);

  /// Stop the server and close all connections
  void stop();

  /// A value was stored: push it to the subscribers (any thread)
  void publish(const std::string &table, double time, double value);

private:
  struct session {
    bool bAll = false;
    std::set<std::string> tables;
    bool subscribed() const { return bAll || !tables.empty(); }
  };

  struct update {
    std::string table;
    double time;
    double value;
  };

  static void eventHandler(struct mg_connection *c, int ev, void *ev_data);
  bool authorized(void *hm) const;
  void run();
  void deliver();
  std::string handleMessage(session &s, const std::string &text);

  std::map<unsigned long, session> m_sessions; ///< Server thread only
  std::atomic<size_t> m_subscribers{ 0 };

  std::mutex m_mutexPending;
  std::deque<update> m_pending;
  uint64_t m_dropped        = 0;
  unsigned long m_listenerId = 0;

  wsConfig m_cfg;
  const CTableApi *m_api = nullptr;
  struct mg_mgr *m_mgr   = nullptr;
  std::thread m_thread;
  std::atomic<bool> m_quit{ false };
  std::string m_certPem;
  std::string m_keyPem;
};

#endif
