# Configure the driver

## Adding the driver to the VSCP daemon

Add the driver to the level II driver section of the VSCP daemon configuration file (default */etc/vscp/vscpd.json*):

```json
"drivers" : {
  "level2" : [
    {
      "enable" : true,
      "name" : "table",
      "path-driver" : "/var/lib/vscp/drivers/level2/libvscpl2drv-table.so",
      "path-config" : "/etc/vscp/table.json",
      "guid" : "FF:FF:FF:FF:FF:FF:FF:FC:88:99:AA:BB:CC:DD:EE:04"
    }
  ]
}
```

| Option | Description |
|--------|-------------|
| `enable` | The driver is loaded if `true`. |
| `name` | A name of your choice for the driver instance. |
| `path-driver` | Path to the driver. |
| `path-config` | Path to the driver configuration file (described below). The JSON itself can also be given here. |
| `guid` | GUID of the driver instance. HLO commands are sent to it, and its answers carry it. |

The driver gets every event the daemon sees and keeps the measurements its tables ask for. Several instances can run at once, each with its own configuration, database and GUID.

## The configuration file

A configuration with one table. Everything except `tables` can be left out; the defaults are shown.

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
      "source" : { "class" : 10, "type" : 6, "sensor-index" : 0 }
    }
  ],
  "logging" : {
    "console-enable-log" : true,
    "console-log-level" : "info",
    "console-pattern" : "[vscpl2drv-table %c] [%^%l%$] %v",
    "file-enable-log" : false,
    "file-log-level" : "info",
    "file-pattern" : "[vscpl2drv-table %c] [%^%l%$] %v",
    "file-path" : "/var/log/vscp/vscpl2drv-table.log",
    "file-max-size" : 5242880,
    "file-max-files" : 7
  }
}
```

The sample configuration that comes with the driver (*/usr/share/vscpl2drv-table/table.json* on Linux) has four tables to start from. The tables are described in [Tables and sources](./tables.md).

Numbers and `true`/`false` can also be written as strings (`"1"`, `"true"`). Times can be given in seconds or as `"90s"`, `"15m"`, `"1h30m"`, `"30d"` or `"2w"`. The driver refuses to start if a setting is wrong, and writes what is wrong to the log.

### Options

| Option | Default | Description |
|--------|---------|-------------|
| `debug` | `false` | Log at debug level: each write to the database and each HLO answer. |
| `database` | see below | The SQLite database file. Its folder is made if it is not there. `":memory:"` keeps the tables in memory only: fast, but gone when the driver stops. |
| `commit-interval` | `1` | How often (seconds, or a time) new values are written to the database, all in one transaction. A query always sees every value, also those not written yet. `0` writes after each batch of events. |
| `hlo` | `true` | Answer [HLO commands](./commands.md). |
| `allow-clear` | `false` | Allow the `clear` command (HLO and websocket), which removes values. |
| `max-queue-size` | `32000` | Events that can wait for the driver. More are dropped, with a warning in the log. |
| `websocket` | off | The [websocket interface](./websocket.md). |
| `tables` | | The tables: see [Tables and sources](./tables.md). At least one is needed. |
| `logging` | | See [Logging](#logging). |

The default database is */var/lib/vscp/vscpl2drv-table/tables.sqlite3* on Linux, */usr/local/var/lib/vscp/vscpl2drv-table/tables.sqlite3* on macOS and *C:/ProgramData/vscp/vscpl2drv-table/tables.sqlite3* on Windows.

### Writing to the database

Values are collected in memory and written together every `commit-interval` (one transaction a second by default). That is what makes the driver fast, and it spares SD cards: a Raspberry Pi with a value a second in each of ten tables writes once a second, not ten times. If the driver is stopped the values waiting are written first; if the computer loses power at most `commit-interval` of values is lost. The database is in WAL mode, so another program can read it (for example `sqlite3`, see the [FAQ](./faq.md#can-i-read-the-database-myself)) while the driver writes.

Values older than a table's `max-age` are removed once a minute.

### Logging

| Option | Description |
|--------|-------------|
| `console-enable-log` | Log to the console (standard output). |
| `console-log-level` | `off`, `critical`, `error`, `warn`, `info`, `debug` or `trace`. |
| `console-pattern` | [spdlog pattern](https://github.com/gabime/spdlog/wiki/3.-Custom-formatting) of the console lines. |
| `file-enable-log` | Log to a file. |
| `file-log-level` | Level of the file log. |
| `file-pattern` | Pattern of the file lines. |
| `file-path` | The log file. Its folder must exist. |
| `file-max-size` | Bytes in a log file before a new one is started. |
| `file-max-files` | Log files kept. |

When it starts the driver writes each table to the log with the number of values in it:

```
[info] Database /var/lib/vscp/vscpl2drv-table/tables.sqlite3: 4 tables.
[info] Table 'outdoor-temperature' (dynamic, max-age 2592000 s): 43120 values.
[info] Table 'outdoor-temperature-day' (rolling, size 288): 288 values.
[info] Table 'indoor-humidity' (dynamic, max-age 31536000 s): 1874 values.
[info] Table 'power' (max, size 1000, not enabled): 0 values.
```

At level `trace` each stored value is logged.

[filename](./bottom-copyright.md ':include')
