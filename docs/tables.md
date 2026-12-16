# Tables and sources

Each entry in `tables` is a table: where its values come from, which of them it keeps, and for how long.

```json
"tables" : [
  {
    "name" : "outdoor-temperature",
    "description" : "Outdoor temperature, every value for 30 days",
    "type" : "dynamic",
    "max-age" : "30d",
    "source" : { "class" : [ 10, 1060 ], "type" : 6, "sensor-index" : 0 }
  },
  {
    "name" : "outdoor-temperature-day",
    "description" : "A value each 5 minutes for the last day",
    "type" : "rolling",
    "size" : 288,
    "min-interval" : "5m",
    "source" : { "class" : 10, "type" : 6, "sensor-index" : 0 }
  }
]
```

| Option | Default | Description |
|--------|---------|-------------|
| `name` | | The table's name, used in the commands. Letters, digits, `_`, `-` and `.`, at most 64. |
| `description` | | Free text, shown by the `info` command. |
| `enable` | `true` | `false` keeps the table and its values but adds no new ones. |
| `type` | `dynamic` | `dynamic`, `rolling` or `max`, see below. `static` (the old name) is the same as `rolling`. |
| `size` | | The number of values of a `rolling` or `max` table (needed for those). |
| `max-age` | | Remove values older than this, for example `"30d"`. Any type. |
| `source` | | Which events give values, see [The source](#the-source). |
| `min-interval` | `0` | Keep at most one value each this long (`"5m"`): the first that comes after the interval. |
| `deadband` | `0` | Keep a value only if it differs from the last kept one by at least this much. |
| `only-changes` | `false` | Keep a value only if it differs from the last kept one. |
| `scale` | `1` | The value kept is *value* × `scale` + `offset`... |
| `offset` | `0` | ...so `"scale" : 1.8, "offset" : 32` keeps °C as °F. |

The first value after the driver starts is always kept; `min-interval`, `deadband` and `only-changes` compare with the last value kept since then.

## The types

| Type | Keeps | Use it for |
|------|-------|------------|
| `dynamic` | Every value, or those younger than `max-age`. | History: "the temperature for the last 30 days", "all the energy readings". |
| `rolling` | The last `size` values: when a new one comes, the oldest goes. | A window that always has the same length: "the last 288 values" (a day of values each 5 minutes) for a diagram. |
| `max` | Up to `size` values. When it is full, it is emptied and starts over. | A batch: collect 1000 values, take them, start over. |

A table's type and size can be changed in the configuration; the change applies to the values that come next. Tables that are removed from the configuration stay in the database until they are removed there (see the [FAQ](./faq.md#how-do-i-remove-a-table)).

## The source

The `source` says which measurement events give the table its values.

| Option | Description |
|--------|-------------|
| `type` | The measurement type (needed): 6 is temperature, 35 relative humidity, 14 electrical power, 13 energy. See [CLASS1.MEASUREMENT](https://grodansparadis.github.io/vscp-doc-spec/#/./class1.measurement). |
| `class` | A class or a list of classes. Without it, any measurement class, see below. |
| `sensor-index` | Only this sensor (0-7 in Level I events, 0-255 in Level II events). |
| `unit` | Only values in this unit (0-3 in Level I events: for a temperature 0 is kelvin, 1 °C, 2 °F). |
| `index`, `zone`, `subzone` | Only events with these (the zone classes and the Level II classes). An event with zone or subzone 255 (all) matches any. |
| `guid` | Only events from this node, 16 bytes like `"FF:FF:FF:FF:FF:FF:FF:FE:B8:27:EB:CF:3A:15:00:01"`. |
| `guid-mask` | The bytes of `guid` to compare: `FF` compares a byte, `00` ignores it. Without it the whole GUID is compared. |

### With a class

With `class`, an event is taken if its class is one of them and its type is `type`. For example `"class" : 10, "type" : 6` takes CLASS1.MEASUREMENT temperatures only. `"class" : [ 10, 522 ]` also takes them when they come from a Level I node through a Level II interface (class 512 + 10).

### Without a class

Without `class`, the driver takes the temperature (or what `type` is) from any measurement class in which it is that measurement:

* CLASS1.MEASUREMENT (10), MEASUREMENT64 (60), MEASUREZONE (65), MEASUREMENT32 (70), SETVALUEZONE (85) and CLASS1.DATA (15), with `type` as the event's type,
* the X1-X4 classes of each (11-14, 61-64, 66-69, 71-74, 86-89), which hold the types above 255: an X1 event's type 6 is measurement type 262 (6 + 256), an X2 event's type 6 is 518 and so on,
* each of them sent over Level II (class + 512),
* CLASS2.MEASUREMENT_STR (1040) and CLASS2.MEASUREMENT_FLOAT (1060).

So `"source" : { "type" : 6 }` collects every temperature, however a node sends it. Add `sensor-index` or `guid` to pick one sensor.

### The measurement events

| Classes | The value | Sensor index, unit | Index, zone, subzone |
|---------|-----------|--------------------|----------------------|
| 10-14, 15 | Coded, see below, data bytes 1-7 | From the coding byte (byte 0) | |
| 60-64 | A double (64-bit), bytes 0-7 | 0, 0 | |
| 70-74 | A float (32-bit), bytes 0-3 | 0, 0 | |
| 65-69, 85-89 | Coded, bytes 4-7 | From the coding byte (byte 3) | Bytes 0-2 |
| 1040 | A string, bytes 4- | Byte 0, byte 3 | Byte 0, 1, 2 |
| 1060 | A double, bytes 4-11 | Byte 0, byte 3 | Byte 0, 1, 2 |
| 512-1023 | As the class - 512, after the 16 GUID bytes | | |

The coded values ([data coding](https://grodansparadis.github.io/vscp-doc-spec/#/./vscp_measurements?id=datacoding)): bits (an unsigned number), a byte, a string, a signed integer, a normalized integer (a signed integer and a power of ten, so 2150 with the exponent byte 0x82 is 21.50) and a single-precision float. All values are kept as doubles (15-16 digits).

The unit of the last value stored is kept with the table and shown by `info`. A table should hold one unit: set `unit` in the source if nodes may send different units.

## Examples

Every temperature from one node, whatever class it uses, for a year:

```json
{ "name" : "garage", "max-age" : "365d",
  "source" : { "type" : 6, "guid" : "FF:FF:FF:FF:FF:FF:FF:FE:B8:27:EB:CF:3A:15:00:01" } }
```

The temperatures of all nodes of one interface (the first 14 bytes of the GUIDs are the same):

```json
{ "name" : "rs485-temps",
  "source" : { "type" : 6, "guid" : "FF:FF:FF:FF:FF:FF:FF:F5:01:00:00:00:00:00:00:00",
               "guid-mask" : "FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:FF:00:00" } }
```

The energy meter's power, at most one value a minute and only changes of 10 W or more:

```json
{ "name" : "power", "min-interval" : "1m", "deadband" : 10,
  "source" : { "class" : 10, "type" : 14, "sensor-index" : 1 } }
```

The level in a 2 m tank, the last 100 values, from a distance sensor (type 2, length) at its top: the level is 2 m minus the distance:

```json
{ "name" : "tank", "type" : "rolling", "size" : 100, "scale" : -1, "offset" : 2.0,
  "source" : { "class" : 65, "type" : 2, "zone" : 3 } }
```

[filename](./bottom-copyright.md ':include')
