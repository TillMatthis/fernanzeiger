# Rest conformance

Every client that rests the panel (doze, sleep, the night face) runs `rest.json` against its `Rest` class: `fz/rest.h` on the ESP32, `Rest.kt` on Android. A client passes when every expectation holds. The behaviour is `design/widgets/assistant.md` ("Rest and night") and `protocol/README.md`.

A scenario is `name`, optional `settings`, `night_mode` (`auto`, `on`, `off`; default `auto`), `zone` (`utc` or `central_europe`; default `utc`) and `steps`. `settings` keys: `doze_s` (300), `idle_s` (60), `quiet_from` and `quiet_to` (`HH:MM`, 22:00 and 07:00), `brightness` (10), `wake_brightness` (50).

Every step has `now_ms` (the monotonic clock the touches and ticks use) and `wall` (the UTC instant of the wall clock, `YYYY-MM-DDTHH:MM:SSZ`). Its `op`:

| `op` | Does |
| --- | --- |
| `tick` | `Rest.tick`. |
| `touch` | `Rest.touch`: a finger went down. |
| `activity` | `Rest.activity`: a message appeared on the tile. |
| `mode` | Sets `night_mode` to the step's `night_mode`, as a `config` from the hub does. |

`expect` may have: `event` (`none`, `doze`, `sleep`, `sleepNow`, `wake`, `rouse`; for `tick` and `touch`). `rouse` is a touch that ends a doze; `wake` ends sleep, `swallow` (`touch`), `state` (`awake`, `dozing`, `asleep`, `awakeAtNight`), `backlight` (percent), `nightFace`, `deadline_ms` (`next_deadline_ms`, -1 for none). It is checked after the step.
