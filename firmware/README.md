# EspressoVibeFlow firmware (ESPHome)

> ⚠️ **Use at your own risk.** This involves mains voltage. The authors are not responsible or liable
> for any damage, loss, injury or other incident arising from its use. See [DISCLAIMER.md](../DISCLAIMER.md).

This page is for changing or extending the firmware. Building the hardware and installing are in the
[main README](../README.md), and everyday use is in [Using EspressoVibeFlow](../docs/using.md).

## Layers
The configuration comes in three layers. Substitutions in a lower layer override the ones above it.

| Layer | File | Holds |
|---|---|---|
| Core | `core.yaml` | The generic firmware, with the entities, control loop, built-in profiles and generic tuning. No machine values |
| Machine | `machines/<machine>.yaml` | Everything that depends on the machine, such as zero-cross widths, its pre-infusion, steam and hot-water detection, mains frequency, minimum power, pump curve. Start from `machines/_template.yaml` |
| Device | e.g. `bambino-pump.yaml` | Your device's name, pins and defaults for the profile, manual power and custom recipes. Includes the other two as packages |

A machine file that leaves out a required value fails `esphome config`. The full list is at the top
of `core.yaml`.

## Files
| Path | Contents |
|---|---|
| `components/psm_pump/` | The pump driver, with pulse-skip modulation and zero-cross detection by pulse width. `pump_curve.h` turns flow into estimated pressure |
| `components/shot_profiles/` | Profile selection, recipe parser, step runner and recommendation (`profile_parser.h`, `profile_runner.h`, `profile_recommend.h`). Serves `/profiles.json` |
| `components/shot_log/` | Shot history (last 20 shots) and per-shot graphs in flash. Serves `/shots.json` and `/shot_trace.json` (`n=live` for the shot running now) |
| `components/bookoo_scale/` | Bookoo Themis Mini scale over Bluetooth |
| `web/profiles.js` | The Live shot chart, profile cards, Shot history, the selected profile's graph and the Recipe syntax box on the web page |
| `net_nodelay.h` | Turns off the TCP Nagle delay on the device's connections, so the web page's events arrive at once (used by `core.yaml`) |
| `bench.yaml`, `bench-test.yaml` | A bench device that simulates a machine on your desk (no mains, no dimmer), and the package it adds |
| `tests/parser_test.cpp` | Host test for the recipe parser, step runner, recommendation and pump curve |
| `tests/convert_test.js` | Host test for the Decent and GaggiMate import (node) |
| `tests/shot_sim.cpp`, `tests/sim_view.html` | Offline shot simulator, and a page that shows its result with the real web page code |
| `secrets.yaml.example` | Copy to `secrets.yaml` and fill in |

## Building and tests
```bash
cd firmware
../.venv/bin/esphome config bambino-pump.yaml        # validate
../.venv/bin/esphome compile bambino-pump.yaml
../.venv/bin/esphome run bambino-pump.yaml --device <IP>
g++ -std=c++17 -o /tmp/pt tests/parser_test.cpp && /tmp/pt
node tests/convert_test.js
```
The parser, runner and pump curve are plain C++, so the host test runs without ESPHome. Before
flashing a device that's in use, check that *Shot running* is off, because the reboot cuts the pump
and aborts a running shot. Using the IP address instead of `bambino-pump.local` avoids a 5 s mDNS
delay on macOS.

## Simulating a shot
The offline simulator runs a recipe through the firmware's own parser, step runner and pressure
estimator, against a simple model of the pump curve, the puck and the scale. It shows when each
step starts, which triggers fire, the grams per stage, the yield and the estimated pressure, with no
hardware at all. Its defaults roughly match a real Bambino shot.
```bash
g++ -std=c++17 -o /tmp/shot_sim tests/shot_sim.cpp
/tmp/shot_sim "Soak 8s 25 until +2g max 15s; Rise 3s 25-100; Extraction 20s 100-60"
/tmp/shot_sim --puck 20:20 --stop 30 "<recipe>"      # a looser puck, stopped at 30 s
/tmp/shot_sim --out tests/sim-data.js "<recipe>"     # then open tests/sim_view.html
```
`--help` lists the options (minimum power, the machine's pre-infusion, puck, lag, no scale, pump
curve). `tests/sim_view.html` shows the result as a Shot history row with its graph, drawn by
`web/profiles.js`. The model is rough, so use it to check how a recipe behaves rather than to
predict a real shot.

## Bench device
`bench.yaml` is the example device plus `bench-test.yaml`, under its own name (`evf-bench`), for a
spare ESP32 on the desk. It feeds a fake Bambino zero-cross pattern from GPIO25 into GPIO18:
3 s of pre-infusion pulses, then full power for *SIM: full-power time*. Jumper the two pins, put an
LED and resistor on GPIO19, and press *SIM: pull a shot*. It tests shot detection, the handover,
profile timing, the web page and the history, but not the scale. Never connect a dimmer to a board
running it.

## Generic tuning
These live in `core.yaml` and can be overridden in a device file:

| Substitution | Default | What it does |
|---|---|---|
| `zc_probe_interval` | 500ms | At power 0, one cycle still passes this often so the shot stays visible |
| `zc_timeout` | 600ms | No valid pulse for this long means the pump isn't called |
| `settle_step_g`, `settle_quiet_ms`, `settle_max_ms` | 0.3 g, 5 s, 90 s | When the drips count as settled for the final yield |
| `weight_min_rise_g`, `weight_rise_max_g`, `weight_drop_max_g` | 3, 3, 0.5 g | Scale filtering for a missing cup, bumps and lifted cups |
| `pressure_smoothing_s`, `pressure_min_power`, `pressure_min_weight_g` | 2 s, 30 %, 1 g | When the pressure estimate is shown and how much it's smoothed |
| `control_interval`, `sensor_interval_ms` | 20ms, 500 | How often the pump power is recalculated and sensors report |

## Further reading
- [Design notes](../docs/DESIGN.md), on how the components work and why.
- [How the zero-cross pulses work](../docs/zero-cross.md).
- [Adding a machine](../docs/adding-a-machine.md).
