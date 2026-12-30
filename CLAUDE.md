# EspressoVibeFlow

**EspressoVibeFlow** is a DIY mod for espresso machines: flow profiling for vibratory pumps (ESP32 + RobotDyn AC
dimmer in series with the pump, **pulse-skip modulation (PSM)**) and temperature control for boilers (MAX31855 + SSR).
**Generic by design:** every feature is optional and machine-specific behaviour lives in machine files. Tested on the
**Breville Bambino** (flow) and the **DeLonghi ECP3630** (temperature), both US 120 V / 60 Hz.
ESPHome firmware in `firmware/`. How it works and why: `docs/DESIGN.md`. Read it before changing it.

## Layout
- `firmware/`: ESPHome project. **Device files** (`breville-bambino.yaml`: flow, scale, shot-weight, history; `delonghi-ecp3630.yaml`: scale, scale-shots, history, temperature, heater, mode-switch, oled) list name, pins and features, and include `machines/<machine>.yaml` (every machine quirk as substitutions; `_template.yaml` for new ones), `core.yaml` (base only) and `features/*.yaml` (one optional feature each; the built-in recipes are in `flow.yaml`). Device-file substitutions override all.
- Features must not refer to each other's ids unless the header says "Needs". Never branch on the machine: differences are values in the machine file, or features in the device file. Use the hook scripts in `features/shared/shot.yaml` (`!extend`) and `shared_state.h`. Run `tests/check_builds.sh` after any change: it validates every mix.
- **Flash wears: write it as little as possible.** Nothing is written on a timer. A shot is one write, settings go together every `flash_write_interval`, and anything temporary (a flush, the boiler buffer) stays in RAM.
- Custom components: `components/boiler_log` (the last 10 minutes of the boiler, `boiler_ring.h` is plain C++), `components/boiler_heater` (SSR heater control: `heater.h`, `pid.h`, `mode_switch.h` are plain C++, tested by `tests/heater_test.cpp`), `components/psm_pump` (FloatOutput: PSM + zero-cross width-based detection; mains frequency and shot-start debounce are settings), `components/shot_profiles` (Select: every profile is an editable text recipe with weight/flow step triggers, plus Manual; `profile_parser.h` + `profile_runner.h` + `profile_recommend.h` (roast and ratio a recipe suits) are plain C++; serves `/profiles.json`), `components/shot_log` (last 20 shots in flash, one block, plus a per-shot trace; serves `/shots.json` and `/shot_trace.json?n=` (`n=live`: the shot running now)), `components/bookoo_scale` (BLE scale). `pump_curve.h` (pressure from flow) and `scale_shot.h` (finds shots from the scale for `scale-shots.yaml`, tested by `tests/scale_shot_test.cpp`) are plain C++. Also `web/page.js` (Live shot chart, profile cards in place of the *Shot profile* dropdown, Shot history, the selected profile's graph under *Profile recipe* and the Recipe syntax box, via `js_include`), `bench.yaml` + `bench-test.yaml` (bench device `evf-bench` that fakes a machine's zero-cross on a spare ESP32), `tests/parser_test.cpp` (host test for the recipe parser, step runner, recommendation and pump curve), `tests/convert_test.js` (node test for the Decent/GaggiMate import, which lives between the converter markers in `web/page.js`), `tests/shot_sim.cpp` + `tests/sim_view.html` (offline shot simulator using the firmware's own parser, runner and `PressureEstimator`; `tests/sim-data.js` is generated and gitignored).
- `docs/zero-cross.md`: how the Z-C pulses are read and turned into shot/pre-infusion/steam/hot-water detection, with the Bambino pattern. `docs/machines/<machine>.md`: per-machine quirks and measurements. `docs/adding-a-machine.md`: how to add one. `docs/flow-profiling-wiring.svg`: dimmer schematic.
- Docs, one job each: `README.md` = overview, features, supported machines side by side, installing, credits; `docs/flow-profiling.md` = dimmer parts, wiring, testing and calibration, why shots aren't stopped; `docs/temperature-control.md` = boiler safety, wiring, settings and first tests; `docs/using.md` = everyday use (web page/HA entities, profiles and recipe syntax, scale, estimated pressure, history, troubleshooting); `firmware/README.md` = for developers (layers, files, building/tests, generic tuning); `docs/DESIGN.md` = internals. Put new content in the one that fits instead of repeating it.
- **Naming:** everything for one machine is called `<brand>-<model>` (`breville-bambino`, `delonghi-ecp3630`): device file, `machines/` file, `device_name`, `docs/machines/` page and its images. The friendly name is always `EspressoVibeFlow ${machine_name}`, and shared page elements live in `core.yaml` and `web/page.js`, never in one feature. Files about a feature are named after the feature. Treat the machines equally in the README.
- `enclosure/`: the 3D-printable box. Only its `README.md`, the three `stl_*.stl`, `render_closed_*.png` and `enclosure_spin_*.gif` are tracked (see `.gitignore`); the OpenSCAD source and tools stay local.
- `LICENSE` (MIT) and `DISCLAIMER.md` (use at own risk, no liability). Keep the short disclaimer notice at the top of every README and every page in `docs/` except `DESIGN.md`.

## Workflows
Use `<IP>` for the device's address (faster than `<device_name>.local` on macOS). Never commit `firmware/secrets.yaml`.

**Set up and build**
```bash
python3 -m venv .venv && .venv/bin/pip install esphome          # ESPHome 2026.11.x, from the repo root
cd firmware && cp secrets.yaml.example secrets.yaml              # Wi-Fi (2.4 GHz), OTA password, api_key = `openssl rand -base64 32`
../.venv/bin/esphome config breville-bambino.yaml                    # validate (a missing machine value fails here)
../.venv/bin/esphome compile breville-bambino.yaml                   # note the RAM / Flash lines
g++ -std=c++17 -o /tmp/pt tests/parser_test.cpp && /tmp/pt       # host test: parser, runner, pump curve ("all passed")
g++ -std=c++17 -o /tmp/ht tests/heater_test.cpp && /tmp/ht       # host test: heater, mode switch, screen timer
g++ -std=c++17 -o /tmp/wh tests/weight_hold_test.cpp && /tmp/wh  # host test: last weight on the OLED
g++ -std=c++17 -o /tmp/br tests/boiler_ring_test.cpp && /tmp/br  # host test: 10-minute boiler buffer
g++ -std=c++17 -o /tmp/ss tests/scale_shot_test.cpp && /tmp/ss   # host test: shots found by the scale
tests/check_builds.sh                                            # validates every mix of features
node tests/convert_test.js                                       # host test: Decent/GaggiMate import ("all passed")
```
Static RAM is about 64 % on the Bambino build (the 20-shot history is held in RAM). Watch it: Wi-Fi and BLE need free heap, and a flaky scale connection after a change can mean memory is short. After hours of uptime the heap fragments, so don't build large strings by appending in a web request (it can abort the device): reserve their size once, or build into a buffer reserved at boot, on the main loop (as `/profiles.json` and `/shot_trace.json` do). Built-in recipes are also checked at compile time by `shot_profiles/select.py`.

**Flash**
- First time over USB: `../.venv/bin/esphome run breville-bambino.yaml`. After that over Wi-Fi: `../.venv/bin/esphome upload breville-bambino.yaml --device <IP>` (after a compile) or `run ... --device <IP>`.
- Before any OTA to a device in use: ask the user, then check it's idle: `curl -s <IP>/binary_sensor/Shot%20running` must be `"value":false` and `curl -s <IP>/sensor/Line%20pulses%20per%20second` should be 0. The reboot cuts the pump and aborts a running shot.
- After flashing, wait ~25 s and verify over REST (for example `/shots.json`, `/profiles.json`, and that `/0.js` serves the new page script: `curl --compressed`). Changing the shot_log storage layout or its preference names starts an empty history: say so and get the user's OK first. Settings live under their own keys and survive.

**Logs and REST**
- Logs: `../.venv/bin/esphome logs breville-bambino.yaml --device <IP>`. Useful tags: `shot` (phases, handover, steps), `shot_log` (logged shots, grams), `zcdiag` (once a second while *Zero-cross logging* is on), `mem` (a warning when free memory or the largest free block gets low; a crash on the previous boot is reported at the next start), `bookoo_scale`. When filtering a live log, use `grep --line-buffered` only (other filters such as `cut` buffer and hide events).
- REST (web_server v3), one request at a time because the device has few sockets: `GET /sensor/<Name>`, `/binary_sensor/<Name>`, `/text_sensor/<Name>`, `/profiles.json`, `/shots.json?offset=0&limit=20`, `/shot_trace.json?n=<shot>` (`n=live`: the shot running now). Writes are POSTs with `-H 'Content-Length: 0'`: `/select/Shot%20profile/set?option=...`, `/number/<Name>/set?value=...`, `/text/Profile%20recipe/set?value=<url-encoded>`, `/switch/Zero-cross%20logging/turn_on`, `/button/<Name>/press`. `POST /shots/clear` empties the history (destructive: ask first).
- Checking the web page: headless Chrome hangs on the page's event stream (use `--timeout`, and it can't go narrower than 500 px), so prefer a real browser. For page-script changes without flashing, load `web/page.js` in a local HTML file that stubs `window.fetch` and sets `window.source = new EventTarget()`, then dispatch fake `state` events (`{id: "sensor/Pump power", value: ...}`).

**Simulate a shot offline (no hardware)**
`g++ -std=c++17 -o /tmp/shot_sim firmware/tests/shot_sim.cpp`, then `/tmp/shot_sim [--puck A:B] [--stop S] [--no-scale] [--out firmware/tests/sim-data.js] "<recipe>"` (`--help` for all options). It prints step start times, triggers, grams per stage, yield and peak estimated pressure. With `--out`, open `firmware/tests/sim_view.html` (headless Chrome works here with `--virtual-time-budget`, since there's no event stream) to see the history row and graph drawn by the real `web/page.js`. Use it to check a recipe or a change to the runner, triggers or estimate before touching the device. Default model ≈ a real Bambino shot (~5 g at handover, ~2 g/s at full power); `--puck 20:20` ≈ a pressurised basket. The control code is shared, so if the runner or `PressureEstimator` changes, the simulator follows automatically; keep the model itself simple.

**Bench device (spare ESP32, no mains, no dimmer)**
`../.venv/bin/esphome compile bench.yaml` checks it builds (do this after core changes). To run it: flash a spare ESP32 with `bench.yaml` (name `evf-bench`, so it doesn't clash with the real device), jumper GPIO25 → GPIO18, LED + 220–330 Ω from GPIO19 to GND, press *SIM: pull a shot*. It covers detection, handover, profile timing, page and history, not the scale. Never run it on the installed device: its Z-C pin is wired to the dimmer.

**Test on the machine (water only first)**
1. With a lamp as the load in a closed box: *Line pulses per second* ≈ 120 (60 Hz).
2. On the machine, idle: *Line pulses per second* must be 0 and *Shot running* off. If not, re-measure with *Zero-cross logging* (`zcdiag`: edges, valid and full-power pulses, widths) and adjust the machine file's widths (see `docs/zero-cross.md`, `docs/adding-a-machine.md`).
3. Blank shot: *Shot phase* goes Machine pre-infusion → profile steps; *Machine pre-infusion time* is set at the handover; the shot appears in `/shots.json` about 2 s after the end.
4. Steam and hot water: *Shot phase* shows Steam / Hot water and the pump power stays 100 (passthrough); no shot is logged.

**Calibrate minimum pump power** (with a real puck)
Set *Shot profile* Manual (not limited by the minimum), handover Auto-detect. After the handover, raise *Manual power* a few % at a time, ~8 s per level. The lowest level with a steady thin stream becomes *Minimum pump power* (and `default_min_pump_power` in the machine file). If the machine flashes an error during profiles (Bambino: cup buttons), raise it.

**Test weight and flow triggers** (needs the scale)
- The scale must show connected (*Scale*), with the cup on it before the press (it's tared ~1.5 s after the press, once the call is known to be a shot). A pressurised basket without coffee gives fast, repeatable flow for testing; confirm with a real puck afterwards.
- Put a test recipe in a Custom slot (select it, then set *Profile recipe*). This one exercises every trigger type and a `max` timeout, and parses:
  `Weigh 5s 30 until 3g max 20s; Gain 5s 40 until +8g max 20s; Fast 5s 100 until 2.5g/s max 10s; Slow 5s 30 until <1.5g/s max 10s; Timeout 3s 60 until +50g max 3s; Finish 10s 80`
- Semantics to check against: with a trigger, the step's time is its ramp time (and its length without a scale); `max` caps the wait and must be ≥ the time. `Ng` is the cup weight since the press and is *skipped* if already met when the step starts (the machine's pre-infusion often leaves a few grams, so prefer `+Ng` early). `+Ng` is weight gained in the step. Flow triggers ignore the first 1 s of a step and must hold 0.5 s. The last step can't have a trigger. *Profile status* shows parse errors.
- Watch the `shot` log for step changes, each change names the trigger, e.g. `Weigh 3.2g 6.1s`, `Timeout max 3s`, `skipped 5.4g` (the simulator prints the same as *Triggers*). Then check the history row's *Stages* (grams per stage) and, in its graph, the trigger labels under the time axis. Click the row for the graph (`/shot_trace.json?n=`).

**Test the pressure estimate**
Needs the scale, the ESP32 in control, power ≥ 30 % and ≥ 1 g in the cup; otherwise it reads NA. Sanity check with the pump curve: steady flow F g/s at raw power d gives F×60/d ml/min at full power, then read bar off `pump_curve` (EP5FM: 114 ml/min ≈ 12 bar, 240 ≈ 9 bar). It is never used for control.

## Design rules (don't regress)
**Firmware**
- **Generic core, machine quirks externalized:** anything that depends on a particular machine (Z-C widths, its pre-infusion, steam/hot-water detection, lockouts, mains frequency, minimum power, pump curve, boiler limits and response) goes in the machine file as a substitution, never hard-coded in `core.yaml`, the features or the components. Keep machine names out of generic UI text (the web page gets the name from `/profiles.json`).
- **Heater safety:** always Off at start; every fault and time limit ends at Off; Off before an update; no restart while a mode is on. Never weaken these, and keep them in `heater.h` where the host test covers them. No boost features (declined).
- **ESPHome with PSM:** whole mains cycles are passed or blocked, never phase-angle.
- **Profiles:** every profile (built-in defaults and Custom 1–10) has an **editable name** (*Profile name*, empty = default) and is a **text recipe editable live** in *Profile recipe* and saved to flash, with **named steps** (name, duration, power or ramp, optional `until` weight/flow trigger + `max`), plus **Manual** (minimum to 100). Without a scale every profile still works, timed.
- **Never stop a shot automatically** (by weight, flow or anything else): a machine like the Bambino errors if its pump is cut from outside (tested: the cut itself works, the machine then faults), and the effect on its thermojet is unknown. Explained in `docs/flow-profiling.md`; keep it a precaution. Weight/flow triggers only move to the next step; the last step runs until the user or the machine stops the shot.
- **Global minimum pump power:** found by calibration. Recipe and Manual powers are % of full pump power; the minimum doesn't let any recipe drop the power below it (0 is still a pause). Manual isn't limited by it.
- **Pre-infusion handover:** detect the machine's own pre-infusion and hand over after it: Auto-detect, Fixed time or Off. **Steam and hot water must stay untouched** (detected and passed through).
- **Shot history:** works with a dimmer (`flow.yaml`) or without (`scale-shots.yaml`: the scale finds the shots). The last 20 shots with time, profile, duration, machine PI, grams (at handover, per stage, final) and what ended each step (labelled under the shot graph's time axis), shown right after the Shot section (the Live shot chart sits above Shot, at the top of the page); clicking a row shows that shot's graph (power, flow, estimated pressure and temperature every 0.5 s, whichever the build measures, from `/shot_trace.json?n=`, one flash entry per slot). The selected profile's name, recipe, graph, status and recommendation are in a Profile section right after Shot history; a Recipe syntax box is at the page bottom.
- **Settings:** every setting is configurable and **persisted to flash**, including the last profile and the manual value. *Reset settings* is on every build and resets only the Configuration section (each feature adds its own to `reset_settings`), never profiles, recipes or target temperatures.
- **Monitoring:** live in Home Assistant and on the web_server v3 page. Keep the entity set small and plainly named.
- **Recommendation is information only:** roast and ratio judged from the recipe's shape (`profile_recommend.h`); built-ins are listed darkest first to match. Never act on it.
- **Estimated pressure is information only:** a rough value from scale flow ÷ raw pump power read off the machine file's `pump_model`/`pump_curve` (datasheet, "bar:ml/min" at full power; empty = no estimate). Never act on it. The web page's *Live shot* chart (power, flow, estimated pressure, temperature vs time) reads the page's own event stream, no extra requests.
- **Drip (final − at stop) is information only:** it depends on the basket; never use it to tune or offset anything.
- **Declined:** phase-angle mode and a PZEM power sensor.
- **Third-party sources:** list every outside library, protocol or data source in the README's *Credits and third-party licences* table, with its licence, and check the licence allows the use. Don't copy outside code without its notice.

## Hardware facts
- **RobotDyn board:** 53 × 27 mm, 27 mm from the solder tips to the heatsink top; 4 × Ø3.2 holes, a pair at each end: 22 mm apart across the board, the pairs 47 mm apart. Mains terminals are **L-IN, L-OUT, N (common)**. The layout is symmetrical, but **L-IN and L-OUT aren't interchangeable**: zero-cross is sensed on the L-IN side. Go by the silkscreen.
- **Logic wiring:** VCC → 3V3 (not 5 V), GND, Z-C → GPIO18, DIM → GPIO19.
- **Snubber:** 100 Ω + 100 nF X2 module, **across the pump** (between the two WAGOs; simpler wiring than across the TRIAC). Recommended, especially with a plain **BTA16-600B** TRIAC (not snubberless). After fitting one, re-measure the Z-C patterns with Zero-cross logging.
- **Mains wiring** (one wire per screw terminal):

  | Point | Wires |
  |---|---|
  | Dimmer L-IN | machine wire A (directly) |
  | Dimmer L-OUT | one wire → pump-live WAGO |
  | Dimmer N | one wire → neutral WAGO |
  | Neutral WAGO (221-415) | machine wire B + pump wire B + dimmer N + snubber T2 |
  | Pump-live WAGO (221-413) | dimmer L-OUT + pump wire A + snubber T1 |
- **Z-C leakage:** some machines' pump switches leak at idle (the Bambino's does: ~55 pulses/s, ~10 ms wide), and the dimmer's Z-C fires on it. The firmware tells real mains apart by **pulse width** (machine file). Measurements: `docs/machines/`. Re-measure with the **Zero-cross logging** switch (logs tag `zcdiag`) before changing Z-C logic.
- **OTA during a shot aborts it:** a reboot cuts the gate. Check *Shot running* (and ask the user) before flashing a device in use.
- **Device web server** has few sockets: fetch sequentially; POSTs need `Content-Length: 0`.
