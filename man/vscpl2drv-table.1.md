% VSCPL2DRV-TABLE(1) VSCP Level II driver
% Åke Hedman, Grodans Paradis AB
% December 2026

# NAME

vscpl2drv-table - VSCP Level II driver that keeps measurements in tables

# SYNOPSIS

**libvscpl2drv-table.so** (Linux), **libvscpl2drv-table.dylib** (macOS), **vscpl2drv-table.dll** (Windows)

A VSCP Level II driver. It is loaded by the VSCP daemon (**vscpd**(8)), VSCP Works or any other program that uses the VSCP Level II driver API, and is configured with the JSON configuration file described below. The path of the configuration file is given to the driver when it is opened (**path-config** in the daemon's driver configuration).

# DESCRIPTION

The driver keeps the values of measurement events in tables in an SQLite database. Each table has a **source**: the measurement type, and optionally the class, sensor index, unit, index, zone, subzone and the GUID (with a mask) of the nodes it takes values from. It understands all measurement classes: CLASS1.MEASUREMENT and its X1-X4 classes, MEASUREMENT64, MEASUREMENT32, MEASUREZONE, SETVALUEZONE, CLASS1.DATA, the same sent over Level II (class + 512), and CLASS2.MEASUREMENT_STR and CLASS2.MEASUREMENT_FLOAT, with every data coding.

A table is **dynamic** (every value, or those younger than **max-age**), **rolling** (the last **size** values) or **max** (fills to **size** values, then starts over). A table can keep at most one value each **min-interval**, only changes larger than a **deadband**, or **only-changes**, and can scale the values (**scale**, **offset**).

New values are written to the database together every **commit-interval** (1 second by default). Queries always see every value.

The tables are read with JSON commands, in CLASS2.HLO events to the driver's GUID (answers of at most 495 bytes, with paging) and over an optional websocket (**websocket**: ws:// or wss://, with a token), where a client can also subscribe to the new values of tables. The commands are help, list, info, get (the values in a time range), last, stats (count, min, max, mean, median, quartiles, standard deviation, variance, sum, first and last), buckets (the mean, min, max, sum, count, first or last value of each interval) and clear (only with **allow-clear**).

# CONFIGURATION

```json
{
  "debug" : false,
  "database" : "/var/lib/vscp/vscpl2drv-table/tables.sqlite3",
  "commit-interval" : 1,
  "hlo" : true,
  "allow-clear" : false,
  "max-queue-size" : 32000,
  "websocket" : {
    "enable" : false,
    "url" : "ws://127.0.0.1:8886",
    "path" : "/tables",
    "token" : ""
  },
  "tables" : [
    {
      "name" : "outdoor-temperature",
      "description" : "Outdoor temperature",
      "type" : "dynamic",
      "max-age" : "30d",
      "min-interval" : 0,
      "deadband" : 0,
      "source" : { "class" : 10, "type" : 6, "sensor-index" : 0 }
    }
  ],
  "logging" : {
    "console-enable-log" : false,
    "file-enable-log" : true,
    "file-log-level" : "info",
    "file-path" : "/var/log/vscp/vscpl2drv-table.log"
  }
}
```

Times can be given in seconds or as "90s", "15m", "1h30m", "30d" or "2w". In commands, **from** and **to** are Unix times, "now", relative times ("-24h"), UTC times ("2026-12-16T10:00:00Z") or local times ("2026-12-16 10:00").

# FILES

*/var/lib/vscp/drivers/level2/libvscpl2drv-table.so*
:   The driver (Debian package).

*/usr/share/vscpl2drv-table/table.json*
:   A sample configuration.

*/var/lib/vscp/vscpl2drv-table/tables.sqlite3*
:   The default database.

# SEE ALSO

**vscpd**(8), **sqlite3**(1). The manual: https://grodansparadis.github.io/vscpl2drv-table/
