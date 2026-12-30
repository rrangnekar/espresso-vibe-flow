# Breville Bambino (BES450)

> ⚠️ **Mains voltage. Use at your own risk.** Unplug the machine before opening it. See
> [DISCLAIMER.md](../../DISCLAIMER.md).

US model, 120 V / 60 Hz, with a thermojet heater and an Ulka EP5FM vibratory pump, whose datasheet
curve gives *Estimated pressure*. A control board runs the pump, the heater and the buttons. The mod
adds a dimmer in series with the pump.

Values are in the [machine file](../../firmware/machines/breville-bambino.yaml), and
[`breville-bambino.yaml`](../../firmware/breville-bambino.yaml) is the device file.

| Feature | State |
|---|---|
| Pump dimmer, profiles | In use on this machine |
| Bluetooth scale | In use. Automatic tare, weight and flow triggers |
| Shot history | Pump power, and with the scale connected, flow and [estimated pressure](../using.md#estimated-pressure) |
| Temperature, heater control, switch, OLED | Not used. The machine controls its own temperature |

<img src="breville-bambino-installed.jpg" width="420" alt="EspressoVibeFlow installed beside a Breville Bambino: the ESP32 and dimmer in their printed enclosure, a Bluetooth scale on the drip tray">

## What changes
Only the pump's two wires, as in the [flow profiling diagram](../flow-profiling-wiring.svg):

1. The control board's switched pump wire goes to the dimmer's L-IN instead of the pump.
2. L-OUT goes to the pump.
3. The pump's other wire stays connected and is also joined to the dimmer's N.

The buttons, pre-infusion, steam and hot water keep working as before. If the ESP32 has no power, the
pump doesn't run. Parts and details are in [Flow profiling](../flow-profiling.md).

## Quirks, and the settings that handle them
- The pump switch leaks at idle. A meter shows about 120 V on the pump wire with the pump off,
  and the dimmer's zero-cross fires about 55 times a second with ~10 ms pulses. Real mains pulses
  are much narrower, so only pulses 0.25 to 6 ms wide count (`zc_valid_width_min`/`_max`). While
  the ESP32 is switching the pump, only narrow pulses (up to 1.2 ms, `zc_full_width_max`) one cycle
  apart count.
- Flash writes cause stray pulses. One or two leakage pulses can look valid during a flash
  write, so a pump call needs 4 valid pulses in a row, each within 40 ms (`shot_start_pulses`,
  `shot_start_max_gap`).
- It has its own pre-infusion, about 8 s at 120 pulses/s with a narrowing width, then full power
  at 60/s. Auto-detect hands over after `default_handover_time` of steady full power. Holding the
  cup button gives a manual pre-infusion that stops at about 6.5 s even if you keep holding, so use a
  low first step in the profile for a longer soak.
- Steam pumps in short bursts about a second apart (`steam_gap_ms`
  200 ms). Hot water starts at full power with no pre-infusion (`hot_water_full_ms` 300 ms,
  `hot_water_max_pi_pulses` 30). Both are passed through untouched.
- After a shot the line shows about 1.5 s of 120/s pulses, which would look like a new shot.
  `shot_restart_lockout_ms` (3 s) ignores them.
- Low flow trips a flow-meter error, and the buttons flash. A minimum power of 10 %
  (`default_min_pump_power`) and the probe stroke every 0.5 s at power 0 avoid it.
- There's no 3-way valve, so the puck drips for a while after the pump stops (5 to 8 g with
  coffee). The history waits for the drips to settle before logging the yield.
- It can't be stopped from outside. If the pump is cut completely mid-shot, the flow stops but
  the machine keeps waiting for its volume. Pressing the button then makes the 1-cup and 2-cup
  buttons flash an error, which clears by itself. The effect of repeated cuts on the thermojet is
  unknown, so the firmware never stops a shot.

## Zero-cross patterns
Measured at 60 Hz with *Zero-cross logging* on. How they're used is explained in
[zero-cross.md](../zero-cross.md#the-breville-bambino).

| State | Pulses/s | Width | Notes |
|---|---|---|---|
| Idle, dimmer passing through | ~55 | ~9.6 ms | Plus ~45 noise edges/s |
| Idle, dimmer TRIAC off | 120 | ~2.9 ms | The same whether or not the machine is calling the pump |
| Idle, ESP32 doing PSM | ~34 valid | mixed | Never narrow pulses one cycle apart |
| Pre-infusion | 120 | 4.6 → 1.5 ms | About 8 s, a bit shorter on the first shot after power-on |
| Full power | 60 | ~480 µs | Very stable |
| ESP32 PSM at X % | about X % × 60 full-power | 0.4 to 0.8 ms | |
| Just after a shot | 120 for ~1.5 s | ~3 ms | Hence the 3 s lockout |
| Manual shot (button held) | 120 | ~2.6 ms, no ramp | Stops at about 6.5 s. Handover at about 7.8 s |
| Steam | bursts of ~8 about 1 s apart | ~480 µs | |
| Hot water | 60 for ~1.5 s, then 120 | ~480 µs, then ~2.3 ms | |
