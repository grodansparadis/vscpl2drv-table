// api.h
//
// The commands of the table driver (JSON in, JSON out), used by both the
// HLO commands and the websocket interface.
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

#ifndef VSCPL2DRV_TABLE_API_H
#define VSCPL2DRV_TABLE_API_H

#include <functional>
#include <string>

#include <nlohmann/json.hpp>

#include "tablestore.h"

/*!
  A time argument: a Unix time (seconds), "now", a time relative to now
  ("-1h", "-30m", "-7d", "-2w", "+10s"), a UTC time ("2026-12-16T10:00:00Z")
  or a local time ("2026-12-16 10:00:00", "2026-12-16T10:00", "2026-12-16").
  @return false if it can not be read
*/
bool
parseTimeArg(const nlohmann::json &j, double now, double &t);

/*!
  A duration: seconds as a number, or "90s", "15m", "1h", "1d", "1w",
  "1h30m".
  @return false if it can not be read
*/
bool
parseDuration(const nlohmann::json &j, double &seconds);

/// A Unix time as UTC "2026-12-16T10:00:00.250Z"
std::string
isoTime(double t);

class CTableApi {

public:
  /*!
    @param store The tables
    @param now The driver's clock
    @param bAllowClear Whether "clear" is allowed
  */
  CTableApi(CTableStore *store, std::function<double()> now, bool bAllowClear);

  /*!
    Run a command
    @param cmd The command ({"op":"get","table":"outdoor",...})
    @param maxBytes If not 0: the answer is made to fit in this many bytes of
      JSON, rows are left out from the end ("truncated" and "next-from" or
      "next-to" tell where to go on)
    @return The answer, with "result" "ok" or "error"
  */
  nlohmann::json handle(const nlohmann::json &cmd, size_t maxBytes = 0) const;

private:
  nlohmann::json rowsJson(const std::vector<tableRow> &rows, bool bIso) const;
  void fit(nlohmann::json &r, size_t maxBytes, bool bDescending, const std::vector<tableRow> *pRows = nullptr) const;

  CTableStore *m_store;
  std::function<double()> m_now;
  bool m_bAllowClear;
};

#endif
