# EspressoVibeFlow

EspressoVibeFlow adds flow profiling and temperature control to espresso machines, using an ESP32 and
a few cheap parts. Every feature is optional: you pick the ones that suit your machine.

- **Flow profiling** for machines with a vibratory (Ulka-style) pump. A RobotDyn AC dimmer in series
  with the pump passes or blocks whole mains cycles. The ESP32 takes over after the machine's own
  pre-infusion, if there is one.
- **Temperature control** for machines with a boiler and thermostats. A probe on the boiler and an SSR
  for the heater give PID brew temperature and a separate steam temperature.

The machine keeps its own controls, and a Bluetooth scale and a small display can be added.

> ⚠️ **Mains voltage. Use entirely at your own risk.** This mod works inside a machine on 120–230 V
> AC. Only build it if you know how to work safely with mains wiring, and unplug the machine before
> opening it. **The authors are not responsible or liable for any damage, loss, injury or other
> untoward incident arising from the use of this project.** See [DISCLAIMER.md](DISCLAIMER.md).

<img src="docs/installed-on-bambino.jpg" width="420" alt="EspressoVibeFlow installed beside a Breville Bambino: the ESP32 and dimmer in their printed enclosure, a Bluetooth scale on the drip tray">

## Why this project
Full controller mods such as [GaggiMate](https://github.com/jniebuhr/gaggimate) are excellent, but
they take over the whole machine, usually with a pressure sensor plumbed into the water path,
a display and changes that are hard to undo. If you want real pressure readings or pressure profiling, GaggiMate is the better choice.

EspressoVibeFlow is a lighter mod.

- It's simple and cheap. Flow profiling needs an ESP32 board and a RobotDyn dimmer module, together under $30.
- Nothing is plumbed in. Flow profiling touches only the pump's two wires, and temperature control only the thermostat wires. Both can be put back to stock.
- Profiles are plain text that you can edit live, without a firmware update.
- Profiles control pump power rather than pressure. With a scale they can also react to flow and
  weight. There's no pressure sensor, by design; with a scale, the firmware gives a rough pressure
  estimate from the pump's datasheet curve instead.
- Temperature control is separate. Leave it out on machines that already have a PID.
- It's meant for machines whose pump runs at full power (with or without an OPV) and a profile will only lower that power.
- You use it from your phone or laptop, on the device's web page or in Home Assistant. A small OLED is optional.
- It's built on ESPHome, so updates go over Wi-Fi and work out of the box.

## Choose your features
Each feature is one line in your device file. Leave a line out and its code isn't built.

| Feature | File in `firmware/features/` | Hardware | Needs |
|---|---|---|---|
| Flow profiling: profiles, pre-infusion handover, steam and hot-water detection | `flow.yaml` | RobotDyn dimmer | |
| Bluetooth scale: weight, flow, step triggers, estimated pressure | `scale.yaml` | Bookoo Themis Mini | `flow` |
| Shot history and live chart | `history.yaml` | | `flow` |
| Boiler temperature | `temperature.yaml` | MAX31855, K-type probe | |
| Brew and steam temperature control | `heater.yaml` | SSR | `temperature` |
| Brew / Off / Steam switch | `mode-switch.yaml` | ON-OFF-ON switch | `heater` |
| Display | `oled.yaml` | 0.96" SSD1306 OLED | |

The two example devices use opposite halves of the list:

| Device file | Features |
|---|---|
| [`bambino-pump.yaml`](firmware/bambino-pump.yaml) | flow, scale, history |
| [`delonghi-ecp.yaml`](firmware/delonghi-ecp.yaml) | temperature, heater, mode switch, OLED |

## Supported machines

Flow profiling should work on any espresso machine with a vibratory pump, and temperature control on
any with a boiler and thermostats. Each machine needs its own machine file.

For flow profiling, the Breville Bambino is the only one tested so far. The zero-cross signal is the firmware's view of what the machine is doing, and it looks
different on every machine. A pump switch may leak at idle (the Bambino's does), each machine has
its own pre-infusion pattern, and steam and hot water have to be told apart from a shot. All of this
has to be measured with the *Zero-cross logging* switch before shots are detected reliably (see
[how the pulses work](docs/zero-cross.md)). A machine that drives its pump in an unusual way may not
be supportable, and no 230 V / 50 Hz machine is tested yet.

| Machine | Files |
|---|---|
| Breville Bambino (US, 120 V / 60 Hz) | [`machines/breville-bambino.yaml`](firmware/machines/breville-bambino.yaml), [notes](docs/machines/breville-bambino.md) |
| DeLonghi ECP3630 (US, 120 V / 60 Hz) | [`machines/delonghi-ecp3630.yaml`](firmware/machines/delonghi-ecp3630.yaml), [notes and wiring](docs/machines/delonghi-ecp3630.md). Temperature control in use, flow profiling not tested |

Everything machine-specific lives in a machine file and can be overridden per device. To add a
machine, see [Adding a machine](docs/adding-a-machine.md).

## Flow profiling
- Shot profiles are one-line recipes such as
  `Soak 8s 10 until +3g max 20s; Ramp-up 3s 10-100; Extraction 10s 100`. There are nine built-in
  profiles (lever, blooming, slow soak, turbo and others), ten custom slots and a Manual mode. On the
  web page you pick one from a grid of cards. Every profile can be edited and renamed from the web
  page or Home Assistant, and restored to its original (a custom slot is cleared).
- Power is % of full pump power. *Minimum pump power* keeps recipes from dropping below the lowest
  level that still flows steadily.
- Decent and GaggiMate profiles can be [imported](docs/using.md#importing-a-profile) from the web page.
- With a [scale](docs/using.md#bluetooth-scale-optional), a step can end on cup weight or flow rate. Without
  one, steps run on their timers.
- The firmware detects the machine's own pre-infusion and takes over after it. Steam and hot water
  are recognised and left alone.
- A live chart on the web page draws pump power, scale flow and
  [estimated pressure](docs/using.md#estimated-pressure) against shot time, from the button press
  even if the page is opened mid-shot.
- The shot history keeps the last 20 shots with profile, timings, power and grams. Click
  a shot to see its graph, with each step and what ended it (a weight, a flow or its time limit).
- *Flush* runs the next shot on Stock profile, then goes back to the profile you had.
- Each profile shows the roast and ratio its recipe suits, for example `medium 1:2 18g/36g`.
- Everything shows up on the ESPHome web page and in Home Assistant.
- Shots are never stopped automatically. You end the shot, or the machine does
  ([why](#why-shots-arent-stopped-automatically)).

![The device's web page: shot history with shot graphs, profile recipe and settings](docs/web-page.gif)

<img src="docs/shot-history-phone.png" width="400" alt="Shot history on a phone: a Declining lever shot with grams per stage and its graph of pump power, flow and estimated pressure">

## Temperature control
- Separate brew and steam temperatures, each with an offset between the boiler sensor and the water.
- PID for brew, with fast heating from cold and after a flush. On/off control for steam. Autotune.
- Modes from a switch on the machine, the web page or Home Assistant.
- Always off after a restart. Time limits, sensor and overheat checks, and a warning if the SSR sticks on.

Wiring, safety and setup are in [Temperature monitoring and control](docs/temperature-control.md). The
rest of this page is about flow profiling, except for installing the firmware.

## What you need
| Qty | Part | Notes |
|---|---|---|
| 1 | ESP32 dev board, e.g. ESP32-DevKitC-32D | Needs Bluetooth (for the scale) and 2 free GPIOs |
| 1 | USB 5 V power supply and cable for the ESP32 | Powers the ESP32 only |
| 1 | RobotDyn AC dimmer, 1 channel, with Z-C and DIM logic pins, 8 A or more | BTA16-600B TRIAC plus opto zero-cross. Logic side on 3.3/5 V |
| 1 | Snubber module, 100 Ω + 100 nF X2, rated for mains (recommended) | Goes across the pump. Worth it with a non-snubberless TRIAC such as the BTA16-600B |
| 1 | 5-way lever connector, e.g. WAGO 221-415, Ideal 30-01L25 | Neutral splice |
| 1 | 3-way lever connector, e.g. WAGO 221-413, Ideal 30-01L33 | Pump-live splice |
| Short lengths | Mains wire, 14 or 16 AWG | Stranded and heat-resistant, e.g. silicone. Nothing thinner than 16 AWG |
| 4 | Dupont jumpers, female to female | Option to solder connections. For VCC, GND, Z-C, DIM to ESP32 |
| 1 | Bookoo Themis Mini scale (optional) | Weight and flow triggers, grams and estimated pressure |

For the optional desk test you also need a jumper wire, an LED and a 220/330 Ω resistor.

**Enclosure:** a 3D-printable box for the dimmer and the ESP32 is included in [`enclosure/`](enclosure/)
(STLs, printing and fitting guide). It holds Ideal In-Sure push-in connectors for the splices in
place of lever connectors, and has its own short parts list.

## Wiring
![Wiring diagram](docs/wiring.svg)

Unplug the machine before opening it. The dimmer sits in series with the pump, so the machine's switched pump wire goes into the dimmer
and the dimmer feeds the pump. If the ESP32 is unpowered, crashed or
rebooting, the pump doesn't run.

| Dimmer | ESP32 |
|---|---|
| VCC | 3V3 (not 5 V) |
| GND | GND |
| Z-C | GPIO18 |
| DIM | GPIO19 |

| Mains point | Wires |
|---|---|
| Dimmer L-IN | The machine's switched pump wire (A) |
| Dimmer L-OUT | One wire to the pump-live connector |
| Dimmer N | One wire to the neutral connector |
| Neutral connector | The machine's other pump wire (B), the pump's wire B, dimmer N, snubber T2 |
| Pump-live connector | Dimmer L-OUT, the pump's wire A, snubber T1 |

Take the dimmer's N from the pump's other wire, not from a neutral elsewhere in the machine. L-IN
and L-OUT aren't interchangeable (the zero-cross is sensed on L-IN), so go by the silkscreen. Put
one wire in each screw terminal and make every splice in the lever connectors.

The snubber protects the TRIAC from the voltage spike the pump's coil kicks back each time the
current stops, and from switching on by itself. If you fit one, recheck the zero-cross patterns
with *Zero-cross logging* afterwards, because it adds a small current path.

## Installing the firmware
```bash
python3 -m venv .venv && .venv/bin/pip install esphome       # ESPHome 2026.11.x
cd firmware && cp secrets.yaml.example secrets.yaml           # Wi-Fi (2.4 GHz), OTA password, api_key (openssl rand -base64 32)
../.venv/bin/esphome run bambino-pump.yaml                    # first time over USB
../.venv/bin/esphome run bambino-pump.yaml --device <IP>      # after that over Wi-Fi
```
For a DeLonghi ECP3630 use `delonghi-ecp.yaml` instead. For another machine, copy the closer of the two,
point its `machine:` package at your machine file (see [Adding a machine](docs/adding-a-machine.md)) and
keep the feature lines you want. A build made for version 1 needs its feature lines added. Don't flash while a shot is running, because the
reboot cuts the pump and the machine aborts the shot.

The web page is at `http://bambino-pump.local` (or the device's IP), and Home Assistant finds the
device automatically.

## Testing and first setup
1. Start on the desk, without mains or the dimmer. Flash the ESP32 with `firmware/bench.yaml`,
   which simulates a machine, then jumper GPIO25 to GPIO18 and connect the LED with its resistor
   from GPIO19 to GND. Press *SIM: pull a shot* on its web page and watch the LED and the Live shot
   chart. Flash `bambino-pump.yaml` (or your own device file) before connecting the dimmer.
2. Next, connect mains with a lamp as the load, in a closed box. *Line pulses per second* should
   read about 120.
3. Then fit it in the machine and use water only. *Line pulses per second* must read 0 at idle. Then try a
   blank shot, steam and hot water, and check that steam and hot water are left alone.
4. Finally, calibrate *Minimum pump power*. It's the lowest power at which water still flows steadily
   through a puck, and no recipe can drop the power below it. Below it the flow can stall, and some machines
   treat too little flow as a fault (the Bambino's cup buttons flash). The Bambino's default is
   10 %.
   - Set *Shot profile* to Manual and the handover to Auto-detect. Manual isn't limited by *Minimum pump power*.
   - Pull a shot with your usual puck or pressurized basket. After the handover, reduce *Manual power* to say 50% and then a few percent at a
     time, holding each level for a few seconds.
   - Enter the lowest level that gives a steady thin stream as *Minimum pump power*.

   If the machine shows an error during a profile, the minimum is too low and it must be raised it a few
   percent. Recalibrate after a big change of basket or grind.

How to use it from there is in [Using EspressoVibeFlow](docs/using.md).

## Why shots aren't stopped automatically
The dimmer could cut the pump completely, say at a target weight, and the flow does stop cleanly.
The machine controller doesn't know that, and keeps waiting for a shot volume that never arrives. On the Bambino, ending the shot after a cut makes the 1-cup and 2-cup buttons flash an error. It clears by
itself on a button press, it's unclear what repeated cuts do to the thermojet heater, which keeps heating even when there is no water flow.

So as a precaution the pump is never stopped. Weight and flow triggers only move a profile to its
next step, and the last step runs until you stop the shot with the machine's button or when the machine
reaches its own volumetric target. Even at its lowest setting the firmware lets one pump stroke through every
0.5 s, so the machine always sees a running shot.

## Work in progress and next steps
- Flow-hold steps, which adjust the power to hold a target flow from the scale.
- More machines with a vibratory pump. Each needs a machine file and its zero-cross measurements
  (see [Adding a machine](docs/adding-a-machine.md)).
- More Bluetooth scales. Each scale has its own protocol, so each needs its own component.

Suggestions and contributions are welcome.

## Documentation
| Document | What's in it |
|---|---|
| [Using EspressoVibeFlow](docs/using.md) | Shots, the web page, profiles and recipe syntax, the scale, estimated pressure, history, troubleshooting |
| [Temperature monitoring and control](docs/temperature-control.md) | Safety, wiring, settings, setting up a boiler, first tests |
| [Firmware](firmware/README.md) | Files, configuration, building and tests, for changing the firmware |
| [How the zero-cross pulses work](docs/zero-cross.md) | How shots, pre-infusion, steam and hot water are detected, with waveforms |
| [Adding a machine](docs/adding-a-machine.md) | Measuring and supporting another machine |
| [Machine notes](docs/machines/) | Quirks and measurements per machine |
| [Design notes](docs/DESIGN.md) | How the firmware works inside, and why |
| [Enclosure](enclosure/README.md) | The 3D-printable box: STLs, printing, fitting the boards and splices, wiring inside |
| [DISCLAIMER.md](DISCLAIMER.md) | Use at your own risk |

`CLAUDE.md` is project context for Claude Code.

## Credits and third-party licences
EspressoVibeFlow's own code is MIT licensed. It builds on these projects and documents:

| Source | Used for | Licence |
|---|---|---|
| [ESPHome](https://github.com/esphome/esphome) | The firmware framework that the custom components plug into | MIT for the Python code generation, GPLv3 for the C++ runtime |
| [ESPHome web server frontend](https://github.com/esphome/esphome-webserver) | The device's web page, which `web/profiles.js` adds to | MIT |
| [ESP-IDF](https://github.com/espressif/esp-idf) | The ESP32 SDK under ESPHome | Apache 2.0 |
| [BOOKOO open-source protocol](https://github.com/BooKooCode/OpenSource) (© 2024 BooKoo) | The Bluetooth protocol the scale component implements. No BooKoo code is copied | MIT |
| [Decent DE1 app](https://github.com/decentespresso/de1app) profile format | Reading Decent JSON profiles for import. No code or profiles are copied | The app is GPLv3 |
| [GaggiMate](https://github.com/jniebuhr/gaggimate) profile format | Reading GaggiMate JSON profiles for import. No code or profiles are copied | The project is CC BY-NC-SA 4.0 |
| [Roboto](https://github.com/googlefonts/roboto-classic) | The OLED font, downloaded at build time | SIL Open Font License 1.1 |
| Ziegler-Nichols reaction curve and Skogestad tuning rules | The autotune method. No code is copied | Published methods |
| Ulka / CEME E models pump datasheet | The E5 "min" flow and pressure values in the Bambino machine file | Manufacturer data, quoted as figures |

ESPHome's C++ runtime is GPLv3, so a firmware binary built from this project is a combined work
under GPLv3. That only matters if you distribute a built binary, in which case GPLv3 asks you to
share the source with it. Product names such as Breville, Bambino, DeLonghi, Ulka, RobotDyn, Bookoo, Decent and GaggiMate are trademarks
of their owners and are used only to say what the project works with.

## License and disclaimer
The project is [MIT](LICENSE) licensed and provided as is, without warranty and at your own risk.
The authors accept no liability for any damage, loss or other incident. Read [DISCLAIMER.md](DISCLAIMER.md) before building.
