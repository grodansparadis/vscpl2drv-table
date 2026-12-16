// wsserver.cpp
//
// Optional websocket interface of the table driver.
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
#include <cstring>
#include <fstream>
#include <sstream>

#include <mongoose.h>
#include <spdlog/spdlog.h>

#include "wsserver.h"

using json = nlohmann::json;

// Updates waiting to be pushed; the oldest are dropped beyond this
static const size_t MAX_PENDING = 10000;

// A client with this much unsent data gets no updates until it catches up
static const size_t MAX_CLIENT_BACKLOG = 4 * 1024 * 1024;

///////////////////////////////////////////////////////////////////////////////
// wsConfig::parse
//

bool
wsConfig::parse(const json &config, std::string &err)
{
  if (!config.contains("websocket")) {
    return true;
  }
  const json &j = config["websocket"];
  if (!j.is_object()) {
    err = "'websocket' must be an object";
    return false;
  }
  try {
    if (j.contains("enable")) {
      bEnable = j["enable"].get<bool>();
    }
    if (j.contains("url")) {
      url = j["url"].get<std::string>();
    }
    if (j.contains("path")) {
      path = j["path"].get<std::string>();
    }
    if (j.contains("token")) {
      token = j["token"].get<std::string>();
    }
    if (j.contains("certificate")) {
      certificatePath = j["certificate"].get<std::string>();
    }
    if (j.contains("key")) {
      keyPath = j["key"].get<std::string>();
    }
  }
  catch (const std::exception &e) {
    err = std::string("'websocket': ") + e.what();
    return false;
  }
  if ((0 != url.rfind("ws://", 0)) && (0 != url.rfind("wss://", 0))) {
    err = "'websocket' 'url' must start with ws:// or wss://";
    return false;
  }
  if (path.empty() || ('/' != path[0])) {
    err = "'websocket' 'path' must start with '/'";
    return false;
  }
  if (token.size() > 255) {
    err = "'websocket' 'token' can be at most 255 characters";
    return false;
  }
  if ((0 == url.rfind("wss://", 0)) && (certificatePath.empty() || keyPath.empty())) {
    err = "a wss:// websocket needs a 'certificate' and a 'key'";
    return false;
  }
  return true;
}

///////////////////////////////////////////////////////////////////////////////
// CWsServer
//

CWsServer::~CWsServer()
{
  stop();
}

static bool
readFile(const std::string &path, std::string &content)
{
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    return false;
  }
  std::stringstream ss;
  ss << in.rdbuf();
  content = ss.str();
  return !content.empty();
}

bool
CWsServer::start(const wsConfig &cfg, const CTableApi *api, std::string &err)
{
  stop();
  m_cfg = cfg;
  m_api = api;

  // Mongoose listens on http(s): a websocket is an upgraded HTTP request
  std::string url = m_cfg.url;
  bool bTls       = (0 == url.rfind("wss://", 0));
  url             = (bTls ? "https://" + url.substr(6) : "http://" + url.substr(5));

  if (bTls) {
    if (!readFile(m_cfg.certificatePath, m_certPem)) {
      err = "can not read the certificate '" + m_cfg.certificatePath + "'";
      return false;
    }
    if (!readFile(m_cfg.keyPath, m_keyPem)) {
      err = "can not read the key '" + m_cfg.keyPath + "'";
      return false;
    }
  }

  mg_log_set(MG_LL_ERROR);
  m_mgr = new mg_mgr;
  mg_mgr_init(m_mgr);
  if (!mg_wakeup_init(m_mgr)) {
    mg_mgr_free(m_mgr);
    delete m_mgr;
    m_mgr = nullptr;
    err   = "can not set up the websocket wakeup";
    return false;
  }
  struct mg_connection *listener = mg_http_listen(m_mgr, url.c_str(), eventHandler, this);
  if (nullptr == listener) {
    mg_mgr_free(m_mgr);
    delete m_mgr;
    m_mgr = nullptr;
    err   = "can not listen on " + m_cfg.url;
    return false;
  }
  m_listenerId = listener->id;

  if (m_cfg.token.empty()) {
    std::string host = url.substr(url.find("://") + 3);
    if ((0 != host.rfind("127.", 0)) && (0 != host.rfind("localhost", 0)) && (0 != host.rfind("[::1]", 0))) {
      spdlog::warn("The websocket interface on {} has no token: anyone who can reach it can read the tables.",
                   m_cfg.url);
    }
  }

  m_quit   = false;
  m_thread = std::thread(&CWsServer::run, this);
  spdlog::info("Websocket interface listening on {}{}", m_cfg.url, m_cfg.path);
  return true;
}

void
CWsServer::stop()
{
  if (nullptr == m_mgr) {
    return;
  }
  m_quit = true;
  if (m_thread.joinable()) {
    m_thread.join();
  }
  m_sessions.clear();
  m_subscribers = 0;
  {
    std::lock_guard<std::mutex> lock(m_mutexPending);
    m_pending.clear();
  }
  mg_mgr_free(m_mgr);
  delete m_mgr;
  m_mgr = nullptr;
}

void
CWsServer::run()
{
  while (!m_quit) {
    mg_mgr_poll(m_mgr, 100);
    deliver();
  }
}

void
CWsServer::publish(const std::string &table, double time, double value)
{
  if ((nullptr == m_mgr) || (0 == m_subscribers)) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(m_mutexPending);
    if (m_pending.size() >= MAX_PENDING) {
      m_pending.pop_front();
      m_dropped++;
    }
    m_pending.push_back({ table, time, value });
  }
  mg_wakeup(m_mgr, m_listenerId, "u", 1); // Wakes mg_mgr_poll at once
}

void
CWsServer::deliver()
{
  std::deque<update> pending;
  uint64_t dropped;
  {
    std::lock_guard<std::mutex> lock(m_mutexPending);
    pending.swap(m_pending);
    dropped   = m_dropped;
    m_dropped = 0;
  }
  if (dropped) {
    spdlog::warn("Websocket: {} values were not pushed (too many waiting).", dropped);
  }
  for (const update &u : pending) {
    std::string msg;
    for (struct mg_connection *c = m_mgr->conns; nullptr != c; c = c->next) {
      if (!c->is_websocket || c->is_closing) {
        continue;
      }
      auto it = m_sessions.find(c->id);
      if ((it == m_sessions.end()) || !(it->second.bAll || it->second.tables.count(u.table))) {
        continue;
      }
      if (c->send.len > MAX_CLIENT_BACKLOG) {
        continue;
      }
      if (msg.empty()) {
        json j = { { "op", "value" },
                   { "table", u.table },
                   { "time", std::round(u.time * 1000.0) / 1000.0 },
                   { "value", u.value } };
        msg    = j.dump();
      }
      mg_ws_send(c, msg.data(), msg.size(), WEBSOCKET_OP_TEXT);
    }
  }
}

// Compare without leaking where the first difference is
static bool
equalConstantTime(const std::string &a, const std::string &b)
{
  unsigned char diff = (a.size() == b.size()) ? 0 : 1;
  for (size_t i = 0; i < a.size(); i++) {
    diff |= static_cast<unsigned char>(a[i] ^ ((i < b.size()) ? b[i] : 0));
  }
  return 0 == diff;
}

// "Authorization: Bearer <token>", or "?token=<token>" for web browsers
bool
CWsServer::authorized(void *ev_data) const
{
  if (m_cfg.token.empty()) {
    return true;
  }
  struct mg_http_message *hm = static_cast<struct mg_http_message *>(ev_data);
  struct mg_str *auth        = mg_http_get_header(hm, "Authorization");
  if (nullptr != auth) {
    std::string value(auth->buf, auth->len);
    if ((value.size() > 7) && (0 == value.compare(0, 7, "Bearer "))) {
      return equalConstantTime(value.substr(7), m_cfg.token);
    }
  }
  char buf[256];
  int n = mg_http_get_var(&hm->query, "token", buf, sizeof(buf));
  return (n > 0) && equalConstantTime(std::string(buf, static_cast<size_t>(n)), m_cfg.token);
}

std::string
CWsServer::handleMessage(session &s, const std::string &text)
{
  json cmd;
  try {
    cmd = json::parse(text);
  }
  catch (const std::exception &ex) {
    return json({ { "result", "error" }, { "error", std::string("bad JSON: ") + ex.what() } }).dump();
  }
  std::string op = (cmd.is_object() && cmd.contains("op") && cmd["op"].is_string()) ? cmd["op"].get<std::string>() : "";
  if (("subscribe" == op) || ("unsubscribe" == op)) {
    json r = { { "op", op }, { "result", "ok" } };
    bool bSub = ("subscribe" == op);
    if (!cmd.contains("tables") || cmd["tables"] == "*") {
      s.bAll = bSub;
      if (!bSub) {
        s.tables.clear();
      }
    }
    else if (cmd["tables"].is_array()) {
      for (const json &t : cmd["tables"]) {
        if (!t.is_string() || !m_api->handle({ { "op", "info" }, { "table", t } })["result"].get<std::string>().compare("error")) {
          return json({ { "op", op }, { "result", "error" }, { "error", "no table " + t.dump() } }).dump();
        }
        if (bSub) {
          s.tables.insert(t.get<std::string>());
        }
        else {
          s.tables.erase(t.get<std::string>());
        }
      }
    }
    else {
      return json({ { "op", op }, { "result", "error" }, { "error", "'tables' must be a list of names or \"*\"" } }).dump();
    }
    size_t n = 0;
    for (auto &it : m_sessions) {
      n += it.second.subscribed() ? 1 : 0;
    }
    m_subscribers = n;
    r["tables"]   = s.bAll ? json("*") : json(s.tables);
    return r.dump();
  }
  json r = m_api->handle(cmd);
  if (("help" == op) && r.contains("ops")) {
    r["ops"].push_back("subscribe");
    r["ops"].push_back("unsubscribe");
  }
  return r.dump();
}

void
CWsServer::eventHandler(struct mg_connection *c, int ev, void *ev_data)
{
  CWsServer *self = static_cast<CWsServer *>(c->fn_data);
  if (nullptr == self) {
    return;
  }
  switch (ev) {
    case MG_EV_ACCEPT:
      if (c->is_tls) {
        struct mg_tls_opts opts;
        memset(&opts, 0, sizeof(opts));
        opts.cert = mg_str_n(self->m_certPem.data(), self->m_certPem.size());
        opts.key  = mg_str_n(self->m_keyPem.data(), self->m_keyPem.size());
        mg_tls_init(c, &opts);
      }
      break;

    case MG_EV_HTTP_MSG: {
      struct mg_http_message *hm = static_cast<struct mg_http_message *>(ev_data);
      if (0 != mg_strcmp(hm->uri, mg_str(self->m_cfg.path.c_str()))) {
        mg_http_reply(c, 404, "", "Not found\n");
        break;
      }
      if (!self->authorized(ev_data)) {
        spdlog::warn("Websocket client refused: wrong or missing token.");
        mg_http_reply(c, 401, "", "Unauthorized\n");
        break;
      }
      mg_ws_upgrade(c, hm, nullptr);
      break;
    }

    case MG_EV_WS_MSG: {
      struct mg_ws_message *wm = static_cast<struct mg_ws_message *>(ev_data);
      std::string answer = self->handleMessage(self->m_sessions[c->id], std::string(wm->data.buf, wm->data.len));
      mg_ws_send(c, answer.data(), answer.size(), WEBSOCKET_OP_TEXT);
      break;
    }

    case MG_EV_CLOSE:
      if (self->m_sessions.erase(c->id)) {
        size_t n = 0;
        for (auto &it : self->m_sessions) {
          n += it.second.subscribed() ? 1 : 0;
        }
        self->m_subscribers = n;
      }
      break;

    default:
      break;
  }
}
