# vscpl2drv-table

![License](https://img.shields.io/badge/license-MIT-blue.svg)
[![Linux](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-linux.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-linux.yml?query=branch%3Amaster+is%3Asuccess)
[![Raspberry Pi arm64](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-raspberry-pi-arm64.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-raspberry-pi-arm64.yml?query=branch%3Amaster+is%3Asuccess)
[![Raspberry Pi armhf](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-raspberry-pi-armhf.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-raspberry-pi-armhf.yml?query=branch%3Amaster+is%3Asuccess)
[![Windows](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-windows.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-windows.yml?query=branch%3Amaster+is%3Asuccess)
[![macOS](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-macos.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/build-macos.yml?query=branch%3Amaster+is%3Asuccess)
[![PDF manual](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/docs-pdf.yml/badge.svg?branch=master)](https://github.com/grodansparadis/vscpl2drv-table/actions/workflows/docs-pdf.yml?query=branch%3Amaster+is%3Asuccess)
[![Project Status: Active](https://www.repostatus.org/badges/latest/active.svg)](https://www.repostatus.org/#active)


<img src="./logo.png" width="100">

**Documentation:** <https://grodansparadis.github.io/vscpl2drv-table/>

  * **Available for**: Linux (also the Raspberry Pi, 32-bit and 64-bit), Windows and macOS
  * **Driver**: libvscpl2drv-table.so (Linux), vscpl2drv-table.dll (Windows), libvscpl2drv-table.dylib (macOS)

## Introduction

A VSCP Level II driver that keeps the values of measurement events in tables, in an SQLite database, and answers questions about them. Tell it which measurements to collect ("the temperature from sensor 0 of any node", "the humidity from this node") and ask it for

* the values over a time range, or the last ones,
* statistics over a range: count, minimum and maximum (and when), mean, median, quartiles, standard deviation, variance, sum, first and last,
* the mean (or minimum, maximum, sum, count, first, last) of each hour or day, for a diagram,

with HLO commands (CLASS2.HLO events, from any VSCP program) or over an optional websocket, where a web page can also follow new values as they come.

* Three table types: **dynamic** (every value, or for a time), **rolling** (the last *n* values) and **max** (fill to *n*, then start over).
* Every measurement event of VSCP: CLASS1.MEASUREMENT and its X1-X4 classes, the 32-bit and 64-bit floating point classes, the zone classes, CLASS1.DATA, Level I over Level II, and CLASS2.MEASUREMENT_STR and MEASUREMENT_FLOAT, with all data codings.
* Filters on the class, type, sensor index, unit, index, zone, subzone and the node's GUID (with a mask); a minimum interval, a dead band, only changes; scale and offset.
* Fast: more than 100 000 values a second, less than a microsecond of the daemon's time per event, see [How fast is it?](https://grodansparadis.github.io/vscpl2drv-table/#/faq?id=how-fast-is-it).
* SQLite and the websocket server (with TLS) are built in: no other library is needed.

## Documentation

The manual is at <https://grodansparadis.github.io/vscpl2drv-table> and [as a PDF](https://github.com/grodansparadis/vscpl2drv-table/releases/download/docs-latest/vscpl2drv-table.pdf). The sources are in the [docs](./docs) folder.

## Install

Download the package for your system from the [releases](https://github.com/grodansparadis/vscpl2drv-table/releases): Debian packages for 64-bit and 32-bit Raspberry Pi OS (arm64, armhf) and PCs (amd64), a ZIP for Windows and a tar.gz for macOS. On Debian, Ubuntu and Raspberry Pi OS:

```bash
sudo apt install ./vscpl2drv-table_x.y.z_arm64.deb
```

Then set up the tables in the configuration and add the driver to the VSCP daemon, see the manual.

## Configuration

```json
{
  "database" : "/var/lib/vscp/vscpl2drv-table/tables.sqlite3",
  "tables" : [
    {
      "name" : "outdoor-temperature",
      "type" : "dynamic",
      "max-age" : "30d",
      "source" : { "class" : 10, "type" : 6, "sensor-index" : 0 }
    }
  ]
}
```

Ask for the last day's statistics with an HLO command to the driver's GUID:

```json
{ "op" : "stats", "table" : "outdoor-temperature", "from" : "-24h" }
```

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build
```

CMake fetches everything that is needed. See [docs/build.md](./docs/build.md) for Windows, macOS and cross-compiling for the Raspberry Pi.

## Other sources of information

 * The VSCP site - https://www.vscp.org
 * The VSCP document site - https://docs.vscp.org/
 * VSCP discussions - https://github.com/grodansparadis/vscp/discussions

## License

The driver code is released under the [MIT license](./LICENSE). The documentation is licensed under Creative Commons BY 4.0.
