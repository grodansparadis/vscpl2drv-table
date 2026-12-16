# FAQ

## How fast is it?

Measured with the test program (`build/test-table`) on a PC with an AMD FX-6350 from 2012, with the database on an ext4 disk:

| What | Time |
|------|------|
| `VSCPWrite` of one event (the time the daemon waits) | 0.4-1.4 µs |
| Events decoded and stored, each in two tables, until a query sees them | 100 000-140 000 a second (200 000-280 000 values) |
| An HLO command in, the answer out (`info`) | 0.1 ms (median; at most 10 ms) |
| `stats` over 100 000 values | 35-60 ms |
| `buckets` over 100 000 values | 60-110 ms |
| A new value to a websocket subscriber | under 1 ms |
| Database size | about 40 bytes a value |

It is the same with the database in memory (`":memory:"`): the values are written in one transaction a second, so the disk is not what limits.

How it gets there:

* `VSCPWrite` only copies a measurement or HLO event to a queue and returns: the daemon does not wait for the database. Other events are thrown away at once.
* A worker thread takes all waiting events at once, decodes each one once and checks it against each table's source (a few comparisons).
* New values are kept in memory and written together, in one transaction, every `commit-interval`. A transaction costs a disk sync; a value in it costs a few microseconds.
* The times have an index, so a range of a table is found without reading the rest of it.

The worst case for the daemon is a full queue (`max-queue-size`, 32 000 events): then events are dropped and the log says how many. At 100 000 events a second that takes a burst of 32 000 events faster than the driver stores them.

On a Raspberry Pi expect it to be several times slower (it is not measured here): still thousands of values a second, far more than a VSCP system sends. A temperature each minute from 100 sensors is under two values a second.

What costs time is queries over many values: `stats` reads every value in the range (for the median and quartiles), so a year of a value a second (31 million) takes about 15 seconds here. For such tables use `min-interval`, or `buckets` with a shorter range.

## How much disk does it use?

About 40 bytes a value with the index. A value each minute for a year is 525 600 values: 21 MB. A value each second for a year is 1.2 GB: use `min-interval`, `deadband` or `max-age`.

## Can I read the database myself?

Yes. It is an SQLite file; each table is `t_<name>` with `id`, `time` (Unix time) and `value`, and `vscp_table_info` has the unit of each table. While the driver runs, open it read only:

```bash
sqlite3 -readonly /var/lib/vscp/vscpl2drv-table/tables.sqlite3 \
  "SELECT datetime(time, 'unixepoch', 'localtime'), value FROM \"t_outdoor-temperature\" ORDER BY time DESC LIMIT 10;"
```

Do not write to it while the driver runs.

## How do I remove a table?

Take it out of the configuration: the driver no longer fills it, but its values stay in the database. To remove them, clear the table first (`{ "op" : "clear", "table" : "..." }` with `allow-clear`), or with the driver stopped:

```bash
sqlite3 /var/lib/vscp/vscpl2drv-table/tables.sqlite3 'DROP TABLE "t_old-table"; DELETE FROM vscp_table_info WHERE name = '"'"'old-table'"'"';'
```

## No values come into a table

* Set `"debug" : true` and the console or file log level to `trace`: each stored value is logged.
* Check the type: the temperature is 6, and with an X1-X4 class (or without `class`) the type of an X1 event is 256 higher.
* `sensor-index`, `unit`, `zone` and `guid` must match: remove them one at a time.
* An event with a value that can not be decoded (too short, a string that is not a number) is skipped.
* `min-interval`, `deadband` and `only-changes` skip values on purpose.

## The answer to an HLO command is cut off

An HLO event holds at most 495 bytes of JSON: about 25 values. Follow `next-from` and `next-after` (see [paging](./commands.md#hlo)), ask for less (`limit`, a shorter range, `buckets`), or use the [websocket](./websocket.md).

## What time zone are the times in?

The times kept and given are Unix times (UTC). `from` and `to` without a `Z` (`"2026-12-16 10:00"`) are the computer's local time, and `"time-format" : "iso"` gives UTC times. Intervals in `buckets` with `align` start on whole UTC hours and days.

## Is the old vscpl2drv-table configuration read?

No, the configuration of the earlier version is not read. The table types are the same (`static` is read as `rolling`); write the tables as described in [Tables and sources](./tables.md).

[filename](./bottom-copyright.md ':include')
