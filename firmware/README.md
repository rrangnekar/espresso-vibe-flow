# EspressoVibeFlow firmware (ESPHome)

> ⚠️ **Use at your own risk.** This involves mains voltage. The authors are not responsible or liable
> for any damage, loss, injury or other incident arising from its use. See [DISCLAIMER.md](../DISCLAIMER.md).

For changing or extending the firmware. Installing is covered in the [main README](../README.md).

## Layers
| Layer | File | Holds |
|---|---|---|
| Core | `core.yaml` | What every build needs: Wi-Fi, web page, Home Assistant, updates, logging. Controls nothing by itself |
| Features | `features/*.yaml` | One file per optional feature, with its entities, logic and generic tuning. No machine values |
| Machine | `machines/<machine>.yaml` | Everything that depends on the machine, as substitutions. Start from `machines/_template.yaml` |
| Device | e.g. `breville-bambino.yaml`, `delonghi-ecp3630.yaml`. Start from `_template.yaml` | Your device's name, pins, defaults and list of features. Includes the others as packages |

The device file overrides the rest. Each feature lists the machine values it needs at its top, and
`esphome config` fails if one is missing.

## Features
| File | Needs | Adds |
|---|---|---|
| `flow.yaml` | | Pump dimmer, shot profiles, shot detection and handover |
| `scale.yaml` | | Bookoo scale: weight, flow, tare button |
| `shot-weight.yaml` | `flow`, `scale` | Automatic tare, weight triggers, grams, estimated pressure |
| `scale-shots.yaml` | `scale`, no `flow` | Shots found by the scale on a machine without a dimmer: shot time, estimated pressure |
| `history.yaml` | `flow` or `scale-shots` | Shot history, live chart |
| `temperature.yaml` | | MAX31855 boiler temperature |
| `heater.yaml` | `temperature` | SSR heater control |
| `mode-switch.yaml` | `heater` | Brew / Off / Steam switch |
| `oled.yaml` | | Display |

How features work together:

- `features/shared/shot.yaml` has empty hook scripts (`shot_started`, `shot_ending`, `shot_ended`, `phase_changed`,
  `cup_settled`) that others add to with `!extend`. They run inside the control loop, so no delays in them.
- Each feature adds its settings to the `reset_settings` script in `core.yaml` the same way.
- `shared_state.h` holds what the display, the history, shot heating and the restart check need. Each feature fills in its part.

## Files
| Path | Contents |
|---|---|
| `components/psm_pump/` | The pump driver, with pulse-skip modulation and zero-cross detection by pulse width. |
| `components/boiler_log/` | The last 10 minutes of the boiler, in RAM. |
| `components/boiler_heater/` | Heater control. `heater.h` has the modes, limits and fault checks, `pid.h` the PID and autotune, `mode_switch.h` the switch. All plain C++ except the small ESPHome wrapper |
| `components/shot_profiles/` | Profile selection, recipe parser, step runner and recommendation (`profile_parser.h`, `profile_runner.h`, `profile_recommend.h`). Serves `/profiles.json` |
| `components/shot_log/` | Shot history (last 20 shots) and per-shot graphs in flash. Serves `/shots.json` and `/shot_trace.json` (`n=live` for the shot running now) |
| `components/bookoo_scale/` | Bookoo Themis Mini scale over Bluetooth |
| `web/page.js` | The page title and layout on every build. With `history.yaml`, the Live shot chart and Shot history. With `flow.yaml`, profile cards, the selected profile's graph and the Recipe syntax box on the web page |
| `net_nodelay.h` | Turns off the TCP Nagle delay on the device's connections, so the web page's events arrive at once (used by `core.yaml`) |
| `shared_state.h`, `screen_timer.h`, `weight_hold.h` | What features tell each other, the OLED's off timer and the last cup weight |
| `features/shared/` | Parts included by more than one feature: the shot entities and the pressure estimate |
| `scale_shot.h`, `pump_curve.h` | Finds shots from the scale, and turns flow into estimated pressure |
| `bench.yaml`, `bench-test.yaml` | A bench device that simulates a machine on your desk (no mains, no dimmer), and the package it adds |
| `tests/parser_test.cpp` | Host test for the recipe parser, step runner, recommendation and pump curve |
| `tests/heater_test.cpp`, `tests/boiler_model.h` | Host test for the heater, switch and screen timer against simulated boilers |
| `tests/weight_hold_test.cpp` | Host test for the last cup weight, with a recorded shot |
| `tests/boiler_ring_test.cpp` | Host test for the 10-minute boiler buffer |
| `tests/scale_shot_test.cpp` | Host test for finding shots from the scale |
| `tests/check_builds.sh` | Validates the example devices and every mix of features |
| `tests/convert_test.js` | Host test for the Decent and GaggiMate import (node) |
| `tests/shot_sim.cpp`, `tests/sim_view.html` | Offline shot simulator, and a page that shows its result with the real web page code |
| `secrets.yaml.example` | Copy to `secrets.yaml` and fill in |

## Building and tests
```bash
cd firmware
../.venv/bin/esphome config breville-bambino.yaml        # validate
../.venv/bin/esphome compile breville-bambino.yaml
../.venv/bin/esphome run breville-bambino.yaml --device <IP>
g++ -std=c++17 -o /tmp/pt tests/parser_test.cpp && /tmp/pt
g++ -std=c++17 -o /tmp/ht tests/heater_test.cpp && /tmp/ht
g++ -std=c++17 -o /tmp/wh tests/weight_hold_test.cpp && /tmp/wh
g++ -std=c++17 -o /tmp/br tests/boiler_ring_test.cpp && /tmp/br
g++ -std=c++17 -o /tmp/ss tests/scale_shot_test.cpp && /tmp/ss
node tests/convert_test.js
tests/check_builds.sh                                 # every mix of features
```
The parser, runner, pump curve and heater are plain C++, so the host tests run without ESPHome. Before
flashing a device that's in use, check that *Shot running* is off and *Heater status* is Off, because
the reboot cuts the pump and turns the heater off. Using the IP address instead of `breville-bambino.local` avoids a 5 s mDNS
delay on macOS.

## Simulating a shot
The offline simulator runs a recipe through the firmware's own parser, step runner and pressure
estimator, against a simple model of the pump curve, the puck and the scale. It shows when each
step starts, which triggers fire, the grams per stage, the yield and the estimated pressure. Its defaults roughly match a real Bambino shot.
```bash
g++ -std=c++17 -o /tmp/shot_sim tests/shot_sim.cpp
/tmp/shot_sim "Soak 8s 25 until +2g max 15s; Rise 3s 25-100; Extraction 20s 100-60"
/tmp/shot_sim --puck 20:20 --stop 30 "<recipe>"      # a looser puck, stopped at 30 s
/tmp/shot_sim --out tests/sim-data.js "<recipe>"     # then open tests/sim_view.html
```
`--help` lists the options (minimum power, the machine's pre-infusion, puck, lag, no scale, pump
curve). `tests/sim_view.html` shows the result as a Shot history row with its graph, drawn by
`web/page.js`. The model is rough, so use it to check how a recipe behaves rather than to
predict a real shot.

## Bench device
`bench.yaml` is the example device plus `bench-test.yaml`, under its own name (`evf-bench`), for a
spare ESP32 on the desk. It feeds a fake Bambino zero-cross pattern from GPIO25 into GPIO18:
3 s of pre-infusion pulses, then full power for *SIM: full-power time*. Jumper the two pins, put an
LED and resistor on GPIO19, and press *SIM: pull a shot*. It tests shot detection, the handover,
profile timing, the web page and the history, but not the scale. Never connect a dimmer to a board
running it.

## Generic tuning
These live in the feature files and can be overridden in a device file:

| Substitution | Default | What it does |
|---|---|---|
| `zc_probe_interval` | 500ms | At power 0, one cycle still passes this often so the shot stays visible |
| `zc_timeout` | 600ms | No valid pulse for this long means the pump isn't called |
| `settle_step_g`, `settle_quiet_ms`, `settle_max_ms` | 0.3 g, 5 s, 90 s | When the drips count as settled for the final yield |
| `weight_min_rise_g`, `weight_rise_max_g`, `weight_drop_max_g` | 3, 3, 0.5 g | Scale filtering for a missing cup, bumps and lifted cups |
| `pressure_smoothing_s`, `pressure_min_power`, `pressure_min_weight_g`, `pressure_min_flow` | 2 s, 30 %, 1 g, 0 (0.5 g/s in `scale-shots.yaml`) | When the pressure estimate is shown and how much it's smoothed |
| `flash_write_interval` | 30 s | Changed settings are written to flash together, this often |
| `shot_lead_s`, `shot_min_temperature` | 15 s, 50 °C | `history.yaml` with a boiler probe: how much of the boiler before the shot is kept, and the coldest boiler that counts as a shot |
| `shot_end_pause_s` | 15 s | `scale-shots.yaml`: less than 1 g in this long ends the shot |
| `shot_min_g`, `shot_min_s`, `shot_max_flow` | 8 g, 8 s, 3 g/s | `scale-shots.yaml`: smaller, shorter or faster than this isn't kept |
| `control_interval`, `sensor_interval_ms` | 20ms, 500 | How often the pump power is recalculated and sensors report |

## Further reading
- [Design notes](../docs/DESIGN.md), on how the components work and why.
- [How the zero-cross pulses work](../docs/zero-cross.md).
- [Adding a machine](../docs/adding-a-machine.md).
