# Using flow profiling

> ⚠️ **Use at your own risk.** This involves a machine on mains voltage. The authors are not
> responsible or liable for any damage, loss, injury or other incident. See [DISCLAIMER.md](../DISCLAIMER.md).

This page covers flow profiling, with the Breville Bambino as the example. For the boiler see
[Temperature monitoring and control](temperature-control.md). Building and installing are covered in the
[main README](../README.md).

## How a shot works
1. You press a cup button. The Bambino runs its own pre-infusion for about 8 s, and the ESP32
   passes it through untouched.
2. Once the Bambino reaches steady full power (for *Handover time*), the ESP32 takes over and runs
   the selected profile step by step.
3. The last step holds until you press the button again or the Bambino reaches its volumetric target.
   The ESP32 never stops a shot ([why](flow-profiling.md#why-shots-arent-stopped-automatically)).
4. Steam and hot water are recognised within about a second and passed through to the machine for control.
5. The shot is added to the history.

## The web page and Home Assistant
The web page (`http://breville-bambino.local`) shows, from top to bottom, Live shot, Shot,
Shot history, Boiler, Scale, Profile, Configuration, Diagnostic, Recipe syntax and the debug log. The title names the
machine, with the selected shot profile's name and its recommendation (or the heater status) under it. Home Assistant gets the same entities. Features that aren't in the build are left out. Every change
is saved to flash within 30 s, so wait that long before unplugging the ESP32.

| Group | Entities |
|---|---|
| Shot | Flush, Shot profile, Manual power, Shot running, Shot phase, Shot time, Pump power, Estimated pressure |
| Boiler | See [Temperature monitoring and control](temperature-control.md#using-it) |
| Scale | Scale, Scale weight, Scale flow, Tare scale, Use scale |
| Profile | Profile name, Profile recipe (with the selected profile's graph), Profile status, Recommendation |
| Configuration | Pre-infusion handover, Handover time, Minimum pump power, Shot end delay, Reset settings, Restart |
| Diagnostic | Line pulses per second, Machine pre-infusion time, Zero-cross logging, Scale battery, Uptime |

A few that need explaining:
- *Shot profile* is a grid of cards on the web page: one per built-in profile, one per Custom slot
  you've filled in or renamed, a "+ New custom" card that picks a blank slot, and Manual. Each card
  shows the recommendation and a small power curve; tap one to select it, and the selected card is
  filled in. Home Assistant shows the same entity as a dropdown.
- *Manual power* appears on the web page only while Manual is selected.
- *Flush* runs the next shot on Stock profile, for flushing the group, then switches back to the
  profile that was selected before. The subheading shows it while it waits, for example
  "Stock profile (flush, then Blooming)". The flush shot isn't saved in Shot history. Steam and hot
  water don't count as that shot. Picking another profile by hand in between cancels the switch back.
- *Recommendation* is the roast and ratio the selected recipe suits, with the output for an 18 g
  dose, for example `medium 1:2 18g/36g`. It's worked out from the recipe's shape (a soak or bloom,
  the peak power, how far it declines, how long it runs), so it follows edits and works for Custom
  and imported recipes too. It's a starting point, not a measurement.
- *Shot phase* is Idle, Machine pre-infusion, Steam, Hot water, Manual or the name of the current step.
- *Pump power* is the raw share of mains cycles reaching the pump. It reads 100 while the machine is
  in charge.
- *Pre-infusion handover* is Auto-detect (recommended), Fixed time or Off. Off runs the profile from
  the first stroke, and then steam and hot water aren't protected.
- *Handover time* is how long full power must be steady in Auto-detect, or the delay after the press
  in Fixed time.
- *Reset settings* puts the Configuration section (handover, handover time, minimum pump power,
  shot end delay, and any offsets, PID values and other boiler settings) back to its defaults. Profiles, recipes,
  names, Manual power and the Brew and Steam temperatures are kept.
- *Minimum pump power* doesn't let any recipe drop the power below it; 0 is still a pause. *Manual
  power* isn't limited by it. Calibrate it once with a puck (see
  [Testing and first setup](flow-profiling.md#testing-and-first-setup)).
- *Line pulses per second* is 0 at idle, about 120 during the Bambino's pre-infusion and about 60
  at full power.

**Live shot** draws pump power, scale flow, estimated pressure and boiler temperature against the time since the button
press (see below for machines without a dimmer), with the machine's pre-infusion shaded and a dashed line at each step. It builds up while the
page is open (a page opened mid-shot fills in the shot so far) and keeps the last shot until the
next one starts.

**Boiler, last 10 minutes** is in the same box when the machine has a boiler probe. It always runs, with or without
a shot or a scale, and shows the temperature, the target (dashed) and heater power. The ESP32 keeps it in memory,
so it's there when you open the page and starts again after a restart.

Move the pointer over any graph, or tap it, for the values at that moment.

**Shot history** keeps the last 20 shots. Each row shows the time, profile, duration, the machine's
pre-infusion time, the weight at handover, the yield and the grams added in each stage (up to the last pump stroke).
Click a row to see that shot's graph, with a value every 0.5 s for up to 100 s. A dashed line marks each step change. Under the time axis are the step
names and, below them, what ended the step before each line: the weight or flow its trigger reached
(`+3.0g`, `2.0g/s`), `max 8s` if the trigger wasn't met in time, or `skipped`. Times come from SNTP.

A graph only shows what was measured:

| Line | Needs |
|---|---|
| Pump power | A dimmer |
| Flow, estimated pressure | The scale, connected |
| Temperature | A boiler probe |

**Without a dimmer** the ESP32 can't see the pump, so the scale finds the shots (`scale-shots.yaml`). With no scale
connected, nothing is logged.
- Time counts from the first drips, or from when the scale's own timer starts, until the coffee stops flowing.
- The shot is saved when the cup is lifted, or once less than 1 g has come in 15 s.
- With heater control, only shots in Brew count, and *Profile* shows the mode and target.
- Rinses aren't saved: over 3 g/s on average, under 8 g, or under 8 s.

Under *Profile recipe* in the Profile section, a graph shows the selected profile's power against time. The step names are under the time axis,
with each step's trigger at the line where it would hand over. It updates when you pick another profile or edit the recipe. **Recipe syntax**, at the bottom, is a short reminder of how recipes are written.

## Shot profiles
Every profile is a one-line recipe. Tap its card (in Home Assistant, pick it in *Shot profile*) and edit *Profile recipe*. The change
is saved straight away, with no re-flash, and *Profile status* shows an error if the recipe doesn't
parse. *Profile name* renames the selected profile; leave it empty to go back to the original name.
An edited or renamed built-in profile has a *Restore original* button next to its graph, which puts
back its built-in name and recipe. A filled-in Custom slot has *Clear slot* instead (tap twice): it
empties the slot, gives back its Custom name and takes its card off the grid. There are nine
built-in profiles, listed from the darkest roast they suit to the lightest, then ten Custom slots
and Manual.

After a rename, the web page shows the new name at once. Home Assistant shows it after the device
restarts or the ESPHome integration is reloaded.
```
<name> <time> <power> [until <trigger>] [max <time>]; ...
Soak 8s 10 until +3g max 20s; Ramp-up 3s 10-100; Extraction 10s 100; Cool off 8s 100-60
```
- Power is % of full pump power: 25 means 25 %. 0 is a pause. *Minimum pump power* doesn't let
  any recipe drop the power below it. A range like `25-100` ramps over the step and then holds.
- A pause still lets one cycle through every 0.5 s, so the ESP32 can tell the shot is still running.
- Time 0 is the handover, not the button press.
- Triggers need the scale and end a step early. `until 3g` waits for that cup weight and skips the
  step if it's already there. `until +4g` waits for 4 g more during the step. `until 1.5g/s` and
  `until <1g/s` wait for the flow to rise above or fall below a value; they ignore the first second
  and must hold for 0.5 s. `max 20s` limits the wait.
- Without a scale, a step with a trigger simply runs its time.
- The last step can't have a trigger. It holds until the shot is stopped, so it can leave out its
  time (`Extraction 100`), unless it's a ramp.
- The machine's pre-infusion often leaves a few grams in the cup, so `+g` triggers are usually more
  reliable than absolute weights for the first step.

## Importing a profile
The import, at the bottom of the web page in the *Recipe syntax* box, turns a profile from another
project into a recipe. It reads:
- Decent profiles, as `.tcl` (such as the community profiles on Decent's site) or `.json` (for
  example from visualizer.coffee);
- GaggiMate profiles, as `.json` (including the files shared on mybrewfolio.com).

The file is read in the browser and nothing is sent anywhere but the device.

### How to use it
1. Under *Import a profile*, choose the file. The converted name, recipe and a list of what was
   changed or left out appear below it.
2. Leave *Leave out its pre-infusion steps* ticked (the machine runs its own pre-infusion before
   the handover), or untick it to keep them. Change *Full power* if needed (see below); the
   recipe updates as you type.
3. Edit the name (up to 32 characters) and the recipe if you like. A name that another profile
   already has gets a number added.
4. Pick a slot in *Save to*. Only Custom 1 to 10 are offered, each with its current name. The
   first empty one is picked for you, and a slot already in use is replaced (the page says so).
5. Press *Save and select*. The slot gets the new name and recipe and becomes the selected profile.
   The profile's graph under *Profile recipe* shows the result.

To rename a slot later, select it and edit *Profile name*. *Clear slot* (under its graph, tap twice)
empties it again and gives back its Custom name.

### Limitations
The pump can only be run at a power, with no pressure or flow sensor, so the conversion is
approximate:
- Pressure and flow targets become power. *Full power* sets which targets count as 100 (by
  default 9 bar or 2 ml/s), and lower targets are scaled down in a straight line, so 1 ml/s is 50.
  The defaults aren't measured: they're typical espresso values, about what a vibratory pump gives
  at full power through a normal puck. Set them to what your machine does at full power, for
  example the average flow of your full-power shots in the history. Real flow isn't proportional
  to power (a tighter puck gives less), so the levels are a rough guide while the shape of the
  profile carries over. Smooth or linear transitions become ramps.
- Weight and flow exits become `until` triggers. When a phase has several, only one is kept.
- Pressure exits, temperatures, pressure and flow limits, and the profile's stop weight are left
  out, and the import lists them. A step that waited for a pressure runs at most 15 s, and a pause
  at the very end is dropped. The shot is never stopped automatically.
- Profiles that differ only in their pre-infusion convert to the same recipe when it's left out.
- Numbers are dropped from step names, since the recipe would read them as times ("Ramp to 9 bar"
  becomes "Ramp to bar").
- Profiles that scan through many flow steps to pick one (such as Decent's adaptive profiles)
  have too many steps for a recipe (255 characters) and can't be imported.
- Names longer than 32 characters lose their bracketed parts first, then are cut at a word.

Treat an imported profile as a starting point and adjust it after a shot or two.

## Bluetooth scale (optional)
Without a scale, steps run on their times. The Bookoo Themis Mini is the only supported scale. It
connects within a few seconds without pairing and reconnects after sleeping. It takes one connection at
a time, so close the phone app. Put the cup on before pressing the button: about 1.5 s
after the press, once it's clear this is a shot, the scale is tared and its timer started (any
scale mode works). Steam and hot water leave the scale alone.

With two machines, turn *Use scale* off on the one that should leave the scale alone. The setting is
kept after a power cut.

The Bambino has no 3-way valve, so the puck keeps dripping after the pump stops (5 to 8 g is typical). The history waits until the weight has been stable for 5 s, up to 90 s, before logging the
yield. Bumps during the shot are ignored. Taring the scale mid-shot is fine too: the weight carries
on from where it was. If the weight rises less than 3 g, the grams are left blank.

## Estimated pressure
There's no pressure sensor, so *Estimated pressure* is worked out from the scale flow, the pump
power and the pump's datasheet curve. With pulse-skip modulation each cycle that gets through is a
full pump stroke, so at 50 % power the pump delivers about half its full-power flow at the current
pressure. Dividing the flow by the power gives that full-power flow, and the curve turns it into
bar. For the Bambino's Ulka EP5FM, from the manufacturer's (Ulka / CEME) datasheet, E5 "min" curve:

| Pressure (bar) | 0 | 2 | 4 | 6 | 8 | 10 | 12 | 13.3 |
|---|---|---|---|---|---|---|---|---|
| Flow at full power (ml/min) | 510 | 435 | 365 | 295 | 225 | 150 | 50 | 0 |

So 1.9 g/s (114 ml/min) at 100 % reads about 10.7 bar, and the same flow at 50 % reads about 8 bar.
The curve is in the machine file as `pump_model` and `pump_curve`, so another pump only needs its
own datasheet values; with `pump_curve` empty there's no estimate.

It's a rough guide:
- It needs the scale, and it only shows while the ESP32 runs the pump, above 30 % power and once a
  gram is in the cup. Flow and power are averaged over about 2 s.
- The scale sees what lands in the cup. That only matches what the pump pushes once the flow is
  steady, so the first seconds of a step and any power change read wrong.
- Near the top of the curve the flow hardly changes, so a small flow error moves the estimate by
  a bar or more.
- Without a dimmer, full pump power is assumed. Below 0.5 g/s there's no estimate, because the pump may be off.
- Real pumps differ from the datasheet with mains voltage, temperature, scale build-up and wear.
- It's the pressure at the pump. The puck pressure reading is always a bit lower.

## Troubleshooting
- If *Shot running* stays on at idle, *Line pulses per second* won't be 0. The leakage pattern has
  probably changed, for example after fitting a snubber, so re-measure it (see
  [how the zero-cross pulses work](zero-cross.md)).
- *Zero-cross logging* writes one `zcdiag` line per second to the log, with pulse counts and widths.
  Turn it off afterwards.
- If the machine flashes an error during a profile, raise *Minimum pump power* a few percent.
- If the extra boxes are missing from the web page, close other tabs showing it and reload. The
  ESP32 only has a few connections.
- If the live chart stops updating during a shot, reload the page: it fills in the shot so far.
- If the device restarts by itself, check the log: a crash is reported at the next start, and
  `mem` warnings show when free memory ran low.
