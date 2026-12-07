# sensor, binary_sensor

Spans: any. 1×1 and 2×1 put the value at the bottom; 2×2 and larger use the large value, as the light tile does. `entity_id` is one `sensor.*` or `binary_sensor.*`; the widget `kind` is `sensor` for both (`binary_sensor` is accepted as a kind too). Needs the hello feature `entity_units`, which makes the hub send each sensor's `unit` and `device_class`.

**Ink.** The off tile, or `options.tint`. A binary sensor that is on: amber (`accent`, `ink`, `onAccent`). Not reported, `unavailable`, `unknown` or an empty state: the tile at 50 % opacity with `—`.

**Anatomy.** The header: `options.label`, else the entity's friendly name from Home Assistant (`name`), else `Sensor`. The icon is `options.icon`, else by device class: `temperature` thermometer; `humidity` and `moisture` droplet; `power`, `energy`, `voltage` and `current` zap; `illuminance` sun; `door`, `window`, `garage_door`, `opening` and `lock` door-open; `motion`, `moving`, `occupancy` and `presence` activity; anything else gauge. Foreground on amber, secondary otherwise. The TODO chip on a placeholder.

**Value.** `semi`, `type.value` (`valueL` on 2×2), tracking `value`, baseline `bottom − pad` (`top + 150` on 2×2), foreground ink. The unit follows in `semi` `unit` (28 px on 2×2), secondary ink, 2 px after the value for `%` and for degrees (`°C`, `°F`), 6 px after it for any other unit. The unit is never cut: the value gives way with an ellipsis. `options.unit` replaces the unit Home Assistant reports; an empty one hides it.

**Numbers.** A state that is a plain decimal (`-?digits(.digits)?`, at most 15 digits) shows German: a comma for the point, a point between thousands.

- Without `options.decimals`: the state's own decimals, at most one, and none from 1000 up (judged after rounding: `999.96` is `1.000`). `21.54` is `21,5`, `45` is `45`, `1523.4` is `1.523`.
- With `options.decimals` (0 to 3): exactly that many (`21.5` with 2 is `21,50`).
- Rounding is half away from zero on the decimal digits, not on a float, and `-0,0` is `0,0`.

Any other state (`Heizen`, `1e3`) is shown as it is. Home Assistant's `unavailable` and `unknown` are not states but `—`.

**Binary sensors.** `on` and `off` become words by device class; a state that is neither is `—`.

| `device_class` | on | off |
| --- | --- | --- |
| `door`, `window`, `garage_door`, `opening`, `lock` | `Offen` | `Zu` |
| `motion`, `moving` | `Bewegung` | `Ruhe` |
| `occupancy` | `Belegt` | `Frei` |
| `moisture` | `Nass` | `Trocken` |
| `smoke` | `Rauch` | `OK` |
| `battery` | `Schwach` | `OK` |
| `connectivity` | `Online` | `Offline` |
| `problem` | `Problem` | `OK` |
| anything else | `An` | `Aus` |

**Tap.** None: the tile does not dim and sends nothing.

**Long press.** The details sheet: page title, the label (the entity's name when the template gives none), and the lines `Art`, `Entität`, `Zustand` (the value and its unit, `21,5 °C`) and, when Home Assistant names one, `Klasse` (the device class).

**Not drawn yet.** `options.secondary` (more entities under the value, as `home.json` asks for on `strom`) and a history graph.

**Tests.** `conformance/sensor.json` holds the number, reading, icon and gap cases. The ESP32 (`host/tests/test_sensor.cpp`) and the Android frame (`SensorConformanceTest.kt`) both run it; a change to the rules above changes that file and both.
