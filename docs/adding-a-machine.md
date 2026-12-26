# Adding a machine

> ⚠️ **Use at your own risk.** This involves mains voltage. The authors are not responsible or liable
> for any damage, loss, injury or other incident arising from its use. See [DISCLAIMER.md](../DISCLAIMER.md).

Everything about a particular machine goes in a machine file under `firmware/machines/`. You only
need the values for the features you use:

- **Flow profiling** needs a vibratory (Ulka-style) pump that the machine switches on and off, with the
  dimmer in series. Follow the steps below.
- **Temperature control** needs a boiler with thermostats that an SSR can replace. See
  [Setting up a machine](temperature-control.md#setting-up-a-machine).
- Machines with both can use both.

## 1. Create the files
```bash
cd firmware
cp machines/_template.yaml machines/<brand>-<model>.yaml
cp _template.yaml <brand>-<model>.yaml
```
In the device file, change `device_name`, `friendly_name`, the pins and the `machine:` package path, and
keep the feature lines you want. `breville-bambino.yaml` is a finished example
for flow profiling and `delonghi-ecp3630.yaml` for temperature control.

## 2. Measure the zero-cross signal
[How the zero-cross pulses work](zero-cross.md) explains what you're looking at.

Select *Stock profile* with the handover on Auto-detect, so the dimmer passes the machine
through unchanged. Turn on *Zero-cross logging* and watch the `zcdiag` lines, then note:

| State | What to note | Setting |
|---|---|---|
| Idle | Pulses/s and width. Leakage shows up as wide pulses | Set `zc_valid_width_max` below them |
| Full power | Width, one pulse per cycle | Set `zc_full_width_max` above them |
| The machine's pre-infusion | Pattern and length | `typical_pre_infusion` and the handover mode |
| Steam and hot water | How each one starts | `detect_*`, `steam_gap_ms`, `hot_water_*` |
| Start of a shot | When steam is recognised, and when the first drops reach the cup | `scale_tare_delay_ms` (between the two) |
| Right after a shot | Anything that looks like a new shot | `shot_restart_lockout_ms` |

*Line pulses per second* must read 0 at idle. If *Shot running* stays on, leakage is getting through
the valid window.

## 3. Choose the handover
- Auto-detect suits a machine whose pre-infusion ends at steady full power.
- Fixed time suits a pre-infusion of known length without a clean end.
- Off is for machines with no pre-infusion of their own. The ESP32 runs the pump from the first
  stroke and steam and hot water aren't detected, so either the machine pumps for nothing else or
  you select Stock profile before steaming.

## 4. Calibrate and check
1. Calibrate *Minimum pump power* (see
   [Testing and first setup](flow-profiling.md#testing-and-first-setup)) and put the value in
   `default_min_pump_power`.
2. Make sure pauses and low power don't trip a flow-meter or pressure error on the machine.
3. Pull blank shots, then real ones, and check that steam and hot water are recognised and left alone.

## 5. Pump curve (optional)
For *Estimated pressure*, set `pump_model` and `pump_curve` from the pump's datasheet. The curve is
the flow at full power for each pressure, written as "bar:ml/min" pairs in rising pressure. Use the curve for your
mains voltage and frequency. If you don't know the pump, leave both empty and there's no estimate.

## 6. Document it
Add `docs/machines/<brand>-<model>.md`, using the Bambino page as a model, and a row in the
*Supported machines* table of the main README.
