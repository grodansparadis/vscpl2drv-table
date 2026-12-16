# vscpl2drv-table

![VSCP logo](./images/logo_100.png)

* **Available for**: Linux (also the Raspberry Pi, 32-bit and 64-bit), Windows and macOS
* **Driver**: libvscpl2drv-table.so (Linux), vscpl2drv-table.dll (Windows), libvscpl2drv-table.dylib (macOS)
* **Document version**: ${/var/document-version} (${/var/creation-time})

## Introduction

vscpl2drv-table is a VSCP Level II driver that keeps the values of measurement events in tables, so they can be shown in a diagram, checked or analysed later. Tell it which measurements to collect, for example "the temperature from sensor 0 of any node" or "the humidity from this node", and it stores the time and the value of each one in an SQLite database. Then ask it for

* the values over a time range (the last 24 hours, yesterday, a given week),
* the last value, or the last few,
* statistics over a range: the count, minimum and maximum (and when), the mean, the median, the quartiles, the standard deviation and variance, the sum, and the first and last values,
* the values put together in intervals: the mean (or minimum, maximum, sum, count, first or last) of each hour or each day, ready for a diagram,

with HLO commands (CLASS2.HLO events, so from any VSCP program) or over an optional websocket, where a web page can also get each new value as it comes.

Each table is one of three types:

* **dynamic**: keeps every value, optionally only for a time ("max-age": 30 days).
* **rolling**: keeps the last *size* values, for example the last 288 (a day of values every 5 minutes).
* **max**: fills up to *size* values, then starts over empty.

A table can take only some of the values: at most one each few minutes, only changes larger than a dead band, or only changes. The values can be scaled (°C to °F).

The driver understands every measurement event of VSCP: CLASS1.MEASUREMENT and the X1-X4 classes, the 32-bit and 64-bit floating point classes, the zone classes, CLASS1.DATA, the Level I classes sent over Level II, and CLASS2.MEASUREMENT_STR and CLASS2.MEASUREMENT_FLOAT, with all their codings (bits, bytes, integers, normalized integers, strings and floating point).

The driver is fast: it stores more than 100 000 values a second on a PC and takes less than a microsecond of the caller's time for each event (see [How fast is it?](./faq.md#how-fast-is-it)). SQLite and the websocket server are built in, so it needs no other library, on any system.

## Contents

* [Install the driver](./install.md)
* [Build the driver from source](./build.md)
* [Configure the driver](./configure.md)
* [Tables and sources](./tables.md)
* [Commands (HLO)](./commands.md)
* [Websocket interface](./websocket.md)
* [FAQ](./faq.md)
* [Useful links](./links.md)
* [Document History](./history.md)

[filename](./bottom-copyright.md ':include')
