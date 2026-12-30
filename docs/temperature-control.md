# Temperature monitoring and control

> ⚠️ **Use at your own risk.** This involves mains voltage and a heated boiler. The authors are not
> responsible or liable for any damage, loss, injury or other incident. See [DISCLAIMER.md](../DISCLAIMER.md).

For machines with a boiler and simple thermostats. Machines that already control temperature
electronically, such as the Breville Bambino, don't need this. There are four features, all optional:

| Feature | Adds | Needs |
|---|---|---|
| `temperature.yaml` | Boiler temperature with an offset, from a K-type probe | |
| `heater.yaml` | Brew and Steam modes, PID, autotune, limits and fault checks | `temperature.yaml` |
| `mode-switch.yaml` | A three-position Brew / Off / Steam switch | `heater.yaml` |
| `oled.yaml` | A 0.96" display | |

Monitoring alone doesn't affect the machine's heating.

## Safety
With `heater.yaml` the SSR replaces the thermostats. The machine's thermal fuse is then the only
cut-off that doesn't depend on the firmware.

- **Keep the thermal fuse**, in series with the heater.
- **Consider keeping the steam thermostat** in series with the SSR as a second cut-off, if it opens
  above the temperatures you use.
- **An SSR can fail on.** The firmware notices the boiler heating while Off and shows *HEATER STUCK
  ON*, but it can't stop it. Use a main switch or switched outlet that cuts all power, and don't
  leave the machine on unattended.
- **Mount the SSR on a heatsink**, rated well above the heater's current, away from water and steam.
- Never connect a computer to the ESP32 while the machine is plugged in.

## Wiring
| Part | Connection |
|---|---|
| MAX31855 | VCC to 3V3, GND, CLK to GPIO16, DO to GPIO5, CS to GPIO15 |
| K-type probe | To the MAX31855's T+ and T-, with 10 nF across them. Use an ungrounded probe, clamped firmly to the boiler |
| SSR output | In series with the heater, where the thermostats were |
| SSR input | + to 5V, - to the collector of an NPN transistor such as an MPS2222A. Emitter to GND, base to GPIO17 through 1k, and 10k from base to GND |
| Switch (ON-OFF-ON) | Middle terminal to GND, one outer terminal to GPIO4 (Brew), the other to GPIO21 (Steam) |
| OLED (SSD1306, I2C) | VCC to 3V3, GND, SDA to GPIO22, SCL to GPIO23 |

The 10k resistor keeps the heater off while the ESP32 starts. A loose probe reads low, and the
boiler then overheats. Every pin can be changed in the device file; GPIO18 and GPIO19 are left for
the dimmer. The [DeLonghi ECP3630](machines/delonghi-ecp3630.md) page has a full schematic.

## Using it
The heater is **always Off after a restart**. Choose Brew or Steam with the switch, on the web page
or in Home Assistant; the latest choice wins. After a restart the switch has to go through the
middle once before it can heat.

- **Brew** heats at full power until the heat on its way will reach the target, then PID holds it. If
  the boiler falls more than *Fast heat below* under the target, it goes back to full power.
- **Steam** works like a thermostat, fully on or off, and swings a few degrees.
- **Boiler ready** comes on once Brew has held within 2 °C for 3 s, or once Steam is hot enough to use.

It turns itself off:
- after 30 minutes in Brew, or 10 minutes after Steam is ready (20 in all)
- when the sensor fails for a few seconds, or the boiler reaches the machine file's trip temperature
- after 90 s of full power without the boiler warming up
- before a wireless update

| Setting | What it does |
|---|---|
| *Brew temperature*, *Steam temperature* | Targets, as displayed |
| *Brew offset*, *Steam offset* | How much hotter the sensor is than the water. Displayed = sensor - offset |
| *External reading* | Type what a thermometer in the water shows and the offset is worked out |
| *Fast heat below* | How far under the target Brew goes back to full power |
| *Shot heating* | How much of the heat taken by a shot's cold water to replace as it flows. 0 is off, 100 % is all of it. Goes by the coffee on the scale, so it needs `scale-shots.yaml` (or `flow.yaml` with `shot-weight.yaml`). Without the scale, PID works alone |
| *PID Kp*, *Ki*, *Kd* | Brew control. Output runs 0 to 1000 |
| *Autotune* | From a boiler below 50 °C: heats at full power for up to 2 minutes, then saves new PID values |
| *Screen off after* | Turns the OLED off after this long with nothing going on. 0 is never. A fault keeps it on |

With a scale connected, the OLED shows temperature and weight side by side. While the scale's timer
runs, the time takes the temperature's place and the temperature moves to the top. The final time stays
for 30 s, and so does the weight after the cup is lifted (`weight_hold` in `features/scale.yaml`).

The sensor is on the outside of the boiler, so it sees changes late, and the reading falls during a
shot. For hotter water in the cup, raise *Brew temperature* or *Brew offset*. Nothing cools the boiler
except water, so after a long flush it can go a few degrees over and take minutes to settle.

A dark screen doesn't mean the boiler is cool or the machine is unplugged.

*Reset settings* puts the whole Configuration section back to the machine file's values, including offsets and
PID values from Autotune. Brew and Steam temperature are kept.

## Setting up a machine
Put these in the machine file. Temperatures are at the sensor.

| Substitution | How to find it |
|---|---|
| `boiler_brew_max`, `boiler_steam_max` | The highest temperatures you allow, whatever is set on the page |
| `boiler_trip` | At least 10 °C above `boiler_steam_max`, and below the thermal fuse |
| `boiler_heat_rate` | From a graph of a cold start in Brew, boiler full: the steepest rise in °C per second |
| `boiler_heat_lag` | From the same graph: about how long the temperature keeps rising after the heater stops |
| `boiler_heat_loss` | Cooling per second divided by the difference to room temperature. 0.0007 suits a small bare boiler |
| `boiler_watts` | Heater power from the label, for *Shot heating* |
| `steam_ready_below` | How far under the steam target the steam is already usable |
| `default_...` | First-boot temperatures, offsets and PID values |

Until you have measured the response, use a rate that is too high and a long lag, so that heating
stops early.

## First tests
1. **Bench, no mains.** The display says OFF and the SSR light is off, also after pressing EN. Choose
   Brew: the light comes on. Off: it goes out. Unplug the probe in Brew: the light goes out and stays out.
2. **Probe.** Warm it with your fingers: the reading rises. If it falls, swap the two probe wires.
3. **On the machine**, with water in the boiler, stay with it for the first Brew and Steam heat-ups
   and watch the temperature on the page. Unplug it if it passes the trip temperature.
