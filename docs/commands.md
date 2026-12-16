# Commands (HLO)

The tables are read with commands: JSON objects with an `op`. The same commands work in [HLO events](#hlo) and over the [websocket](./websocket.md).

```json
{ "op" : "stats", "table" : "outdoor-temperature", "from" : "-24h" }
```

```json
{ "op" : "stats", "result" : "ok", "table" : "outdoor-temperature", "count" : 1440,
  "min" : -7.3, "min-time" : 1797387480.0, "max" : -1.2, "max-time" : 1797426060.0,
  "mean" : -4.214, "median" : -4.4, "sum" : -6068.16, "stdev" : 1.62, "variance" : 2.6244,
  "lower-quartile" : -5.5, "upper-quartile" : -2.9,
  "first" : -6.1, "first-time" : 1797370860.0, "last" : -2.4, "last-time" : 1797457200.0 }
```

Each answer has `"result" : "ok"`, or `"result" : "error"` and an `error` text, and repeats `op` and `table`.

## The commands

| `op` | Options | Answer |
|------|---------|--------|
| `help` | | `ops`: the commands. |
| `list` | `details` | `tables`: the names. With `"details" : true` each as `{ "name", "type", "count", "last", "last-value" }`. |
| `info` | `table` | `type`, `description`, `count`, `size`, `max-age`, `unit`, `first` and `last` (times), `last-value`. |
| `get` | `table`, `from`, `to`, `limit`, `order`, `after` | `rows`: `[ time, value ]` pairs in the range, oldest first (`"order" : "desc"`: newest first). `limit`: at most this many. |
| `last` | `table`, `count` | `rows`: the `count` (default 1) newest values, newest first. |
| `stats` | `table`, `from`, `to` | `count`, `min`, `min-time`, `max`, `max-time`, `mean`, `median`, `sum`, `stdev`, `variance`, `lower-quartile`, `upper-quartile`, `first`, `first-time`, `last`, `last-time`. |
| `buckets` | `table`, `from`, `to`, `interval`, `function`, `align` | `rows`: `[ start, value ]` for each interval with values: the `function` (`mean`, `min`, `max`, `sum`, `count`, `first`, `last`; default `mean`) of the values in it. `interval` default `"1h"`. |
| `clear` | `table`, `from`, `to` | `removed`: values removed, in the range or all (without `from` and `to`). Only with `"allow-clear" : true`. |

Every command except `help` and `list` needs a `table`. Every command with a range takes `"time-format" : "iso"` to get times as text (`"2026-12-16T10:00:00.000Z"`) instead of numbers.

### Times

Times in answers are Unix times (seconds since 1970-01-01 UTC) with milliseconds. `from` and `to` can be

| Form | Example | Meaning |
|------|---------|---------|
| A number | `1797415200` | A Unix time. |
| `"now"` | | Now. |
| Relative | `"-24h"`, `"-7d"`, `"-1h30m"`, `"+10m"` | From now. |
| UTC | `"2026-12-16T10:00:00Z"` | Time zone Z: UTC. |
| Local | `"2026-12-16 10:00"`, `"2026-12-16"` | The computer's time zone (`T` or a space; seconds can be left out). |

Without `from` and `to` a range is the last 24 hours. Both are inclusive.

### Statistics

`stdev` and `variance` are those of a sample (divided by *n* - 1; 0 for one value). `median`, `lower-quartile` and `upper-quartile` are interpolated between the values around them (the same as `PERCENTILE.INC` in a spreadsheet). `min-time` and `max-time` are when the lowest and highest values came (the first time, if several). Values are given with 12 significant digits.

### Intervals

`buckets` puts the values of the range into intervals and gives one value for each, for a diagram with one point an hour or a bar a day. The intervals start at `from`: with `"align" : true` they start on whole multiples of the interval, so `"interval" : "1h", "align" : true` gives whole hours and `"1d"` whole UTC days (the first interval then starts before `from`, to be whole). Intervals with no values are left out.

```json
{ "op" : "buckets", "table" : "outdoor-temperature", "from" : "-6h", "interval" : "1h", "function" : "max", "align" : true }
```

```json
{ "op" : "buckets", "result" : "ok", "table" : "outdoor-temperature", "function" : "max", "interval" : 3600.0,
  "rows" : [ [ 1797436800.0, -3.1 ], [ 1797440400.0, -2.8 ], [ 1797444000.0, -2.4 ],
             [ 1797447600.0, -2.2 ], [ 1797451200.0, -2.4 ], [ 1797454800.0, -2.6 ], [ 1797458400.0, -2.4 ] ] }
```

## HLO

Send a CLASS2.HLO command event (class 1028, type 1) to the driver, from any VSCP program (VSCP Works, the daemon's TCP/IP interface, a script):

| Bytes | Content |
|-------|---------|
| 0-15 | The driver's GUID (the `guid` in the daemon's driver configuration). |
| 16 | `0x20`: JSON, not encrypted. |
| 17- | The command. |

The driver answers with a CLASS2.HLO response event (class 1028, type 2) from its GUID: bytes 0-15 are the GUID of the sender of the command, byte 16 is `0x20`, and the answer follows. Turn HLO off with `"hlo" : false`.

An event holds at most 512 bytes of data, so an answer is at most 495 bytes of JSON: about 25 rows. A longer answer is cut, and says so with `"truncated" : true` and where to go on:

```json
{ "op" : "get", "result" : "ok", "table" : "outdoor-temperature", "rows" : [ ... ],
  "truncated" : true, "next-from" : 1797416990.25, "next-after" : 50213 }
```

Ask again with `"from"` set to `next-from` and `"after"` set to `next-after` (the row the last answer ended with: values with the same time are not lost or repeated), until an answer has no `truncated`. For `"order" : "desc"` and for `last` it is `next-to` instead of `next-from`, so the next command is a `get` with `"order" : "desc"`, `"to"` and `"after"`. For `buckets` `next-from` is the start of the next interval. `stats` and `info` answers always fit. For a large number of values the [websocket](./websocket.md) is better: it has no such limit.

### Example: the command as a TCP/IP `send` line

The VSCP daemon's TCP/IP interface sends an event with `send head,class,type,obid,datetime,timestamp,GUID,data...`. This Python makes the line for a command:

```python
import json

DRIVER = "FF:FF:FF:FF:FF:FF:FF:FC:88:99:AA:BB:CC:DD:EE:04"   # The driver's GUID
cmd = {"op": "last", "table": "outdoor-temperature"}

data = bytes.fromhex(DRIVER.replace(":", "")) + b"\x20" + json.dumps(cmd).encode()
print("send 0,1028,1,0,,0,-," + ",".join(str(b) for b in data))
```

The answer comes to the client as a CLASS2.HLO event (`retr` or `rcvloop`): the JSON is the data after the first 17 bytes.

[filename](./bottom-copyright.md ':include')
