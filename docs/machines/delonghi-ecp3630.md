# DeLonghi ECP3630

> ⚠️ **Mains voltage. Use at your own risk.** Unplug the machine before opening it. See
> [DISCLAIMER.md](../../DISCLAIMER.md).

US model, 120 V / 60 Hz, one boiler for brew and steam, two thermostats and a vibratory pump. No
electronics: one knob switches everything. The mod replaces the thermostats with an SSR controlled by
the ESP32. A pump dimmer can be added.

Values are in the [machine file](../../firmware/machines/delonghi-ecp3630.yaml), and
[`delonghi-ecp3630.yaml`](../../firmware/delonghi-ecp3630.yaml) is the device file.

| Feature | State |
|---|---|
| Temperature, heater control, switch, OLED | In use on this machine |
| Bluetooth scale | In use. Without a dimmer it gives weight, flow, shot time and a tare button, but no automatic tare |
| Shot history | Flow, temperature and [estimated pressure](../using.md#estimated-pressure), for shots with the scale connected. The pump curve is from the parts list (Ulka 120 V, 52 W), not read off this pump |
| Pump dimmer, profiles | Not fitted or measured yet. The pump values in the machine file are the template's |

<img src="delonghi-ecp3630-installed.jpg" width="420" alt="EspressoVibeFlow on a DeLonghi ECP3630 in Steam: the display shows the temperature and the cup weight, above the Brew/Steam switch, with a Bluetooth scale on the drip tray">

![The DeLonghi ECP3630's web page: the boiler temperature climbing until Boiler ready comes on, then the settings](delonghi-ecp3630-web-page.gif)

*A recorded heat-up after a flush, about ten times faster than real time.*

## How the stock machine works
![Stock wiring](delonghi-ecp3630-stock.svg)

The knob has two common terminals, A and B, and contacts 2 and 4, each with a front and a back tab.
Front is the side with the printed letters.

| Terminal | Stock wire |
|---|---|
| 4 front | Blue, from the cord |
| 4 back | Brown, to the pump |
| B | Thick red, through the thermal fuse to the heater, and thin black to the red lamp |
| A | Black, joined to the cord's black side |
| 2 back | Grey, from the link between the thermostats |

- **On:** current goes through the fuse, the heater and both thermostats in series. The brew
  thermostat opens first and holds brew temperature.
- **Steam:** contact 2 bypasses the brew thermostat, so the boiler climbs until the steam one opens.
- **Pump:** as On, and the pump runs. A shot and hot water both use this position; the steam valve
  decides where the water goes.
- **Off:** opens the blue side only. The other side stays connected to the heater.
- The green lamp sits across the thermostats and lights when one opens. The red lamp is on whenever
  the heater circuit has power.

This comes from photos and meter readings of one machine. Wire colours can differ, so check yours.

## What changes
![Modified wiring](delonghi-ecp3630-wiring.svg)

You need an ESP32 board with its own USB supply, a MAX31855 and a K-type ring probe, an SSR for the heater
with a heatsink, an NPN transistor with 1k and 10k resistors, a 10 nF capacitor, an ON-OFF-ON switch and
a 0.96" SSD1306 OLED.

1. Photograph and label the thermostat wires.
2. Steam thermostat, heater side: move the red wire, with the thin green-lamp wire, to SSR output 1.
3. Brew thermostat, the side not linked to the other one: move **all** its black wires to SSR
   output 2 and keep them joined. Other parts are fed through them.
4. Remove both thermostats, the grey link and the grey wire to knob contact 2 back. Insulate any
   end you leave in.
5. Clamp the probe's ring under a thermostat nut on the boiler.
6. Wire the low-voltage side as drawn. Keep it well away from the mains wires.

Everything else stays stock, including the thermal fuse. Read the
[safety notes](../temperature-control.md#safety) first, including the one on keeping the steam thermostat.

What's different afterwards:

- Set the knob to On and choose Brew or Steam on the switch. The knob's Steam position powers the
  heater too, but no longer sets the temperature.
- The knob still runs the pump, and Off still cuts the heater. The ESP32 then reports
  *Not heating* if a mode is selected.
- The green lamp is lit while the heater is off, so use *Boiler ready* or the OLED instead.

## Adding the pump dimmer
Brown (knob 4 back) goes to the dimmer's L-IN, L-OUT to the pump, and the dimmer's N to the pump's
other wire. Logic pins are as on every other machine (see [Flow profiling](../flow-profiling.md#wiring)).
In the device file, uncomment `flow` and `shot_weight` and remove `scale_shots`.

The knob switches the pump directly and there's no pre-infusion, so the handover is set to *Off* and
the ESP32 runs the profile from the first stroke. Hot water looks the same as a shot. Select *Stock
profile* before drawing it. The zero-cross values still have to be
[measured](../adding-a-machine.md#2-measure-the-zero-cross-signal).

## Measurements
| | |
|---|---|
| Heating, boiler full | about 0.95 °C/s at full power |
| Heating, boiler partly empty | about 1.4 °C/s, with more overshoot |
| Delay from heater to sensor | about 30 s for most of the heat |
| PID | Kp 22, Ki 0.02, Kd 400 |
| During a shot | the sensor fell 13 °C, from 113 to 100 °C |
| During a shot, *Shot heating* 100 % | the sensor fell about 7 °C in 47 s (one coffee, 36 g) |
| Brew offset | 18 °C, chosen by taste |
