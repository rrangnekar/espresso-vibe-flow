# Design notes

How the firmware is put together, and why. Machine measurements are in [`docs/machines/`](machines/),
and the zero-cross signal is explained in [zero-cross.md](zero-cross.md).

## Layers and features
The **device file** holds the name, pins, defaults and the list of features, and includes the rest as
packages. The **machine file** (`machines/<machine>.yaml`) holds every machine-specific value as a
substitution. **`core.yaml`** is the base, and each file in **`features/`** adds one optional feature.
A feature has no defaults for machine values, so leaving one out fails `esphome config`.
Substitutions in the device file override all of them.

A feature can't refer to an entity that may not be in the build. `flow.yaml` therefore owns the values
others add to it (`cup_g`, `cup_flow`, NAN without a scale) and calls empty hook scripts that
`shot-weight.yaml` and `history.yaml` extend. `shot_ending` cleans up the measurements and `shot_ended` logs
them, so the order of the packages doesn't matter. `shared_state.h` does the same job for the display and the
history.

No code asks which machine it runs on. Machines differ only in their machine file (values), their device file
(pins and features) and what the hardware can sense. A shot's entities, hooks and pressure estimate are in
`features/shared/`, included by both ways of finding a shot: `flow.yaml` (the dimmer sees the pump) and
`scale-shots.yaml` (the scale sees the coffee). `history.yaml` and the web page only see the result.

## Pump output (`psm_pump`)
A Bresenham accumulator decides once per mains cycle whether to pass it, and the gate is held for
the whole cycle because a vibratory pump makes one stroke per cycle. Phase-angle control isn't used.
The interrupt runs on both zero-cross edges. Leading edges clock the cycles, and trailing edges
measure the pulse width that separates real mains from leakage. All timing windows are derived from
`mains_frequency`. At power 0, one cycle still passes every `zc_probe_interval` (500 ms), otherwise a
running shot would look idle.

## Shot detection and handover
*Shot running* is a template binary sensor with a `delayed_off` (*Shot end delay*). A new shot
restarts the profile at t = 0, and new calls are ignored for `shot_restart_lockout_ms` after a shot.

Before any handover, each pump session is classified. A gap longer than `steam_gap_ms` followed by
more pumping is steam. Steady full power for `hot_water_full_ms` with almost no pre-infusion pattern
before it is hot water. Both are passed through for the rest of the session, and either detector can
be turned off per machine.

The handover is Auto-detect (full power steady for *Handover time*), Fixed time (a delay after the
press) or Off (the ESP32 runs the pump from the start, without steam or hot-water protection).

## Profiles (`shot_profiles`)
Every profile is a text recipe. `features/flow.yaml` holds the defaults, `profile_parser.h` parses them, and
`select.py` repeats the same checks at compile time so a bad default fails the build. The *Profile
recipe* text entity shows and edits the selected profile, and *Profile name* renames it. Recipes
(`recipe:<default name>`), names (`name:<default name>`) and the selection are saved per slot under
its default name, so a rename keeps everything. Names live in fixed buffers that the select's
options point at, and a rename replaces the option list. Invalid recipes aren't saved, and *Profile
status* explains why.

`profile_recommend.h` (plain C++, checked by `tests/parser_test.cpp`) gives *Recommendation*: a roast
level and a ratio rounded to a whole or half, from the parsed steps. A soak (low-power steps before
the first strong one, weighted by power and trigger wait) and a pump-off bloom point to lighter
roasts; a peak under about 78 % reads as a turbo shot; a long decline or bloom-and-taper points to
longer ratios. The weights are fitted so the built-in recipes land where they're meant to, and
`features/flow.yaml` lists the built-ins in that order, darkest first. It's information only and never
changes a shot. `/profiles.json` carries it per profile (`rec`) for the page's subheading and cards.

*Flush* remembers the selected profile (`flush_prev`, in RAM only, so a restart cancels the flush) and selects
`flush_profile` (Stock profile). When that shot ends, its trace is dropped instead of logged and
the stored profile is selected again; picking a profile by hand in between cancels the return.
`/profiles.json` reports the pending return (`flush_to`) for the subheading.

The import (`web/page.js`, between the converter markers, tested by `tests/convert_test.js`)
reads Decent (JSON, or the older Tcl list format) and GaggiMate JSON in the browser and turns it
into a recipe. Pressure targets map to
power linearly up to 9 bar and flow targets up to 2 ml/s; weight and flow exits become triggers;
everything else is dropped and listed. Saving selects the slot and sets its name and recipe through
the usual entities.

`profile_runner.h` runs a copy of the profile from the handover. Power is % of full pump power: 0 is a pause
and 100 is full. *Minimum pump power* doesn't let any recipe drop the power below it. Triggers only move to the next step:

- `until 3g` waits for a cup weight measured from the press, and the step is skipped if that weight
  is already there.
- `until +4g` waits for weight gained during the step.
- `until 1.5g/s` and `until <1g/s` watch the scale flow. They ignore the first second of a step and
  must hold for 0.5 s.
- `max` limits the wait. Without a scale, a step runs its duration.

The last step can't have a trigger and may leave out its time (it holds from its start), and the
firmware never stops a shot. The README explains why.
`/profiles.json` feeds the profile graph and carries the machine name and typical pre-infusion.

## Estimated pressure
With PSM every passed cycle is a full stroke, so at raw power *d* the pump delivers about *d* times
its full-power flow at the current pressure. `features/shared/pressure.yaml` averages the scale flow and *d* over
`pressure_smoothing_s`, divides one by the other, and reads the pressure off the machine file's
`pump_curve` (`pump_curve.h`, plain C++ with a host test). It only runs while the ESP32 is in
control, or during a shot found by the scale (at full power, above `pressure_min_flow`). It also needs
`pressure_min_power` and `pressure_min_weight_g` in the cup; otherwise the sensor is unknown. The pump model and curve are machine values because they depend on the pump
fitted, and an empty curve turns the estimate off. It's an estimate, not a measurement, because the
scale sees the cup rather than the pump and the curve is flat near the top. Nothing in the firmware acts
on it.

## Scale (`bookoo_scale`)
The Bookoo Themis Mini connects over BLE, found by its name prefix `BOOKOO_SC`, and reconnects on
its own. It's tared `scale_tare_delay_ms` (machine file) after the button press, once the pump call
isn't steam or hot water: stop timer, then tare + start twice, which zeroes it and starts the timer in
timing, weight and auto mode (auto mode ignores a lone tare + start while it still counts the last
shot as running or done). About 1.5 s later the reading is checked and a warning is logged if it
isn't ~0 g; the cup weight is tracked from then. Implausible readings (bumps, presses, a lifted cup) are
filtered out. A tare on the scale during the shot or the drips (its button, or its auto mode) shows
as a jump to about 0 g from at least 3 g; the firmware keeps a running offset so the cup weight
counts on from before it, and ignores the scale's flow for 1.5 s so the tare's dip can't fire a flow
trigger. A lifted cup reads negative instead (the press tared with the cup on). The history records the weight at the last pump stroke and again once the drips
settle. The difference is drip, which depends on the basket and is shown for information only.

## Shot history (`shot_log`)
The last 20 shots are kept in flash as a small header plus one block of records, and in RAM (about
250 bytes each, so the count is kept small). `/shots.json?offset=0&limit=20` serves them newest
first. POST `/shots/clear` empties the history. Each record keeps the grams added in each stage as text
(`Machine PI:2.1|Soak:2.0|Extraction:28.4`), worked out from the cup weight at every phase change
and at the last pump stroke, and how each triggered step ended (`Soak +2.0g 6.1s, Peak max 8s`,
`Hold skipped 5.4g`), which the shot graph shows under its time axis.

Each slot also has a trace in its own flash entry (`shot_trace_<slot>`, about 800 bytes, or 1.9 KB with a boiler probe). It holds
pump power, scale flow, estimated pressure and, with `temperature.yaml`, temperature every 0.5 s for up to 100 s, plus up to 10 phase changes.
It's recorded in RAM from the button press. With a boiler probe it also has heater power, the settings used, the
15 s before the shot (copied from the boiler buffer below) and 30 s of recovery.

A shot is written to flash once, with its trace, when the recovery and the final weight are in (at most 30 s after
the end). A restart or an update writes it sooner; losing power before then loses it. Shots with the boiler below
`shot_min_temperature` and rinses are never written. `/shot_trace.json?n=<shot>`
serves one trace when its history row is clicked, and `n=live` serves the shot running now (for a
page opened mid-shot). The web server runs in its own task, so the
request asks the main loop to read flash and waits for it.

Without a dimmer, `scale_shot.h` finds shots in the scale's readings: 0.5 g within 5 s, away from any jump, starts
one. It ends when readings stop fitting a filling cup for 2 s, or after 15 s with less than 1 g. The shot time
ends at the last gram that took under 3 s.

## Boiler buffer (`boiler_log`)
Temperature, target and heater power once a second for the last 10 minutes, in a 3 KB ring buffer in RAM. Never
written to flash. `/boiler.bin` serves the buffer as it is in memory, so a request needs no free heap; the layout is in
`boiler_ring.h` and read by `readBoiler()` in `web/page.js`.

## Heater control (`boiler_heater`)
`heater.h` is plain C++ and is tested against simulated boilers. It gets every sensor reading and is
called on every loop, and its answer is the SSR's state. It always starts Off, and every fault and time
limit ends at Off.

The sensor sees heat late (about 30 s on the DeLonghi), so the code tracks the heat still on its way and
judges by where the temperature is heading. Brew heats fully on or off until 2 °C below the target, or
until all the heat has arrived, then PID takes over. The PID adds the power that replaces heat lost at the
target and stops integrating at its limits. Steam is on/off throughout. A partly empty boiler heats
faster, so Brew also goes by the measured rise.

Heat can be added but not taken away, so a false low reading warms the boiler. The probe is therefore read
four times a second and passed on as the median of 9, the PID's slope is taken over 6 s, and the stuck-SSR
check needs six readings to agree.

Shot heating adds up the heat that a shot's cold water takes, from the grams in the cup plus what the puck holds,
and asks for power until it is replaced. The larger of that and the PID's power is used. It stops with the shot.

Limits and response come from the machine file as `BoilerConfig`, and `__init__.py` rejects limits that
don't rise in order. Autotune is a step test: full power from cool, the steepest rise and the delay read
off the curve, and gains from Skogestad's rules.

A restart turns the heater off, so the Wi-Fi restart in `core.yaml` waits while a mode is selected or
a fault is showing.

## Web page and entities
`web/page.js` puts the Live shot chart just above ESPHome's Shot section and the Shot history
box right after it (inside the entity table's shadow DOM, kept in place by a MutationObserver) the selected profile's graph and step table right after the *Profile recipe* row, and a Recipe syntax box at the bottom. The graph is redrawn soon after the page's event stream reports a change to the profile, recipe, minimum or handover.
On the page, a grid of profile cards (name, recommendation and a small power curve) replaces ESPHome's
*Shot profile* dropdown, which stays in Home Assistant; the cards take new names from `/profiles.json`,
so a rename shows at once. *Manual power* is shown only while Manual is selected. The profile's
entities (name, recipe, status, recommendation) form their own Profile section after Shot history.
The page's colours use CSS `light-dark()`, so they follow ESPHome's light/dark toggle.
It also turns ESPHome's two-column layout (entities beside a half-width log) into one centred
column with the debug log last, adds the machine name to the page title, and shows the selected profile
and its recommendation (or the heater status) under it in place of ESPHome's "started ... ago" line (that time is the *Uptime* entity instead).
The page asks the device what it has, never which machine it is: a chart line, table column or section without data
is left out, and temperature gets its own panel under the other lines.
Requests go one at a time with retries, because the ESP32's web server has few sockets. The live
chart listens to the page's own event stream (`window.source`) for *Pump power*, *Scale flow*,
*Estimated pressure*, *Boiler temperature*, *Shot running* and *Shot phase*. Its only request is
`/shot_trace.json?n=live` (the trace recorded so far) when the page is opened mid-shot. Home Assistant
gets the same entities.

To keep that stream prompt, `net_nodelay.h` turns off Nagle's algorithm on the device's TCP sockets
(checked once a second): with it on, each small event waits for the browser's delayed
acknowledgement, which limits the page to about 5 events a second. Sensors that repeat the same value send it at most
once a minute.

| Group | Entities |
|---|---|
| Everyday | Flush, Shot profile, Manual power, Profile name, Profile recipe, Recommendation |
| During a shot | Shot running, Shot phase, Shot time, Pump power, Estimated pressure |
| Settings | Pre-infusion handover, Handover time, Minimum pump power, Shot end delay, Reset settings, Restart |
| Diagnostic | Line pulses per second, Machine pre-infusion time, Profile status, Zero-cross logging, Uptime |
| Scale | Scale, Scale weight, Scale flow, Scale battery, Tare scale, Use scale |
| Boiler | Brew, Steam, Off, Boiler temperature, Boiler ready, Heater status, Brew temperature, Steam temperature, Heater power |
| Boiler settings | External reading, Brew offset, Steam offset, Fast heat below, Shot heating, PID Kp, PID Ki, PID Kd, Autotune, Screen off after |
| Boiler diagnostic | Sensor without offset, Electronics temperature |

## Gotchas
- `${sensor_interval}.0f` inside a lambda breaks the compile, so there's a separate
  `sensor_interval_ms` substitution.
- A select's `current_option()` returns a `StringRef`; use `.c_str()`.
- The placeholder `api_key` in `secrets.yaml.example` fails validation until you replace it.
- Flashing during a shot aborts it, because the reboot drops the gate.
- REST POSTs to the web server need a `Content-Length` header or they return 411.
- The ESP32 only sees 2.4 GHz Wi-Fi.
- After hours of uptime the heap is fragmented: plenty free in total, but no large block. A string
  grown by appending in a web request needs a block twice its size and aborts the device when there
  isn't one. Responses are built on the main loop into a buffer reserved at boot (`/profiles.json`),
  or reserve their full size once (`/shots.json`, `/shot_trace.json`). The `mem` log warns when the
  largest free block gets small.
- The shot history is held in RAM (about 250 bytes a shot), which is why it keeps 20.

## Notes
Pump pressure and flow aren't linear in power, so a power percentage isn't a pressure (see the
estimate above for the closest the firmware gets). Too little
power can trip a machine's flow-meter check, which is why the minimum is calibrated with a puck.
