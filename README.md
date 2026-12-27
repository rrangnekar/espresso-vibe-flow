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

| Breville Bambino | DeLonghi ECP3630 |
|---|---|
| <img src="docs/machines/breville-bambino-installed.jpg" width="400" alt="EspressoVibeFlow installed beside a Breville Bambino, with a Bluetooth scale on the drip tray"> | <img src="docs/machines/delonghi-ecp3630-installed.jpg" width="400" alt="EspressoVibeFlow on a DeLonghi ECP3630 in Steam: the display shows the temperature and the cup weight, above the Brew/Steam switch, with a Bluetooth scale on the drip tray"> |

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
- It's built on ESPHome, so updates go over Wi-Fi.

## Choose your features
Each feature is one line in your device file. Leave a line out and it isn't in the build: no pins, no
memory and nothing on the web page.

| Feature | File in `firmware/features/` | Hardware | Needs |
|---|---|---|---|
| Flow profiling: profiles, pre-infusion handover, steam and hot-water detection | `flow.yaml` | RobotDyn dimmer | |
| Bluetooth scale: live weight and flow, tare button | `scale.yaml` | Bookoo Themis Mini | |
| Weight in shots: automatic tare, step triggers, estimated pressure | `shot-weight.yaml` | | `flow`, `scale` |
| Shot history and live chart | `history.yaml` | | `flow` |
| Boiler temperature | `temperature.yaml` | MAX31855, K-type probe | |
| Brew and steam temperature control | `heater.yaml` | SSR | `temperature` |
| Brew / Off / Steam switch | `mode-switch.yaml` | ON-OFF-ON switch | `heater` |
| Display | `oled.yaml` | 0.96" SSD1306 OLED | |

## Supported machines
| | Breville Bambino (BES450) | DeLonghi ECP3630 |
|---|---|---|
| Notes and wiring | [Breville Bambino](docs/machines/breville-bambino.md) | [DeLonghi ECP3630](docs/machines/delonghi-ecp3630.md) |
| Device file | [`breville-bambino.yaml`](firmware/breville-bambino.yaml) | [`delonghi-ecp3630.yaml`](firmware/delonghi-ecp3630.yaml) |
| Machine file | [`machines/breville-bambino.yaml`](firmware/machines/breville-bambino.yaml) | [`machines/delonghi-ecp3630.yaml`](firmware/machines/delonghi-ecp3630.yaml) |
| Features used | flow, scale, shot weight, history | temperature, heater, mode switch, OLED, scale |
| Not used | Boiler features: it controls its own temperature | Pump features: no dimmer fitted, not tested |
| Mains tested | US, 120 V / 60 Hz | US, 120 V / 60 Hz |

Other machines should work with a machine file of their own: flow profiling on any with a vibratory
pump, and temperature control on any with a boiler and thermostats. A machine that drives its pump
in an unusual way may not be supportable, and nothing at 230 V / 50 Hz is tested yet.

## Make a build for your machine
1. In `firmware/`, copy the two templates and name them after your machine:
   ```bash
   cp _template.yaml gaggia-classic.yaml
   cp machines/_template.yaml machines/gaggia-classic.yaml
   ```
2. In the device file (`gaggia-classic.yaml`), set `device_name`, point `machine:` at your machine file, and
   delete the feature lines you don't want. For temperature control only, that leaves:
   ```yaml
   packages:
     machine: !include machines/gaggia-classic.yaml
     core: !include core.yaml
     temperature: !include features/temperature.yaml
     heater: !include features/heater.yaml
   ```
3. Check the pins for those features. The rest can stay or go.
4. In the machine file, set `machine_name` and fill in the parts for your features. The pump and boiler
   values have to be measured: see [Adding a machine](docs/adding-a-machine.md).
5. Check it with `../.venv/bin/esphome config gaggia-classic.yaml`. It names anything that's missing.
6. [Install it](#installing-the-firmware).

You can add or remove a feature later: change the line and install again. Settings are kept.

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
  ([why](docs/flow-profiling.md#why-shots-arent-stopped-automatically)).

![The Breville Bambino's web page: shot history with shot graphs, profile recipe and settings](docs/machines/breville-bambino-web-page.gif)

<img src="docs/shot-history-phone.png" width="400" alt="Shot history on a phone: a Declining lever shot with grams per stage and its graph of pump power, flow and estimated pressure">

Parts, wiring and setup are in [Flow profiling](docs/flow-profiling.md).

## Temperature control
- Separate brew and steam temperatures, each with an offset between the boiler sensor and the water.
- PID for brew, with fast heating from cold and after a flush. On/off control for steam. Autotune.
- Modes from a switch on the machine, the web page or Home Assistant.
- Always off after a restart. Time limits, sensor and overheat checks, and a warning if the SSR sticks on.

![The DeLonghi ECP3630's web page: the boiler temperature climbing until Boiler ready comes on, then the settings](docs/machines/delonghi-ecp3630-web-page.gif)

*A recorded heat-up after a flush, about ten times faster than real time.*

Wiring, safety and setup are in [Temperature monitoring and control](docs/temperature-control.md).

## Installing the firmware
```bash
python3 -m venv .venv && .venv/bin/pip install esphome       # ESPHome 2026.11 or later
cd firmware && cp secrets.yaml.example secrets.yaml           # Wi-Fi (2.4 GHz), OTA password, api_key (openssl rand -base64 32)
../.venv/bin/esphome run <machine>.yaml                       # first time over USB
../.venv/bin/esphome run <machine>.yaml --device <IP>         # after that over Wi-Fi
```
`<machine>` is `breville-bambino` or `delonghi-ecp3630`. For another machine, see
[Make a build for your machine](#make-a-build-for-your-machine).

The web page is at `http://<machine>.local` (or the device's IP), and Home Assistant finds the device
automatically. Follow the first tests for [flow profiling](docs/flow-profiling.md#testing-and-first-setup)
or [temperature control](docs/temperature-control.md#first-tests) before using it.

Don't update while a shot is running or the heater is on: the restart cuts the pump and turns the
heater off.

**Upgrading from version 1:** `bambino-pump.yaml` is now `breville-bambino.yaml`, and its address
changes from `bambino-pump.local` to `breville-bambino.local`. Your own device files need their
feature lines added.

## Work in progress and next steps
- Flow-hold steps, which adjust the power to hold a target flow from the scale.
- More machines with a vibratory pump. Each needs a machine file and its zero-cross measurements
  (see [Adding a machine](docs/adding-a-machine.md)).
- More Bluetooth scales. Each scale has its own protocol, so each needs its own component.

Suggestions and contributions are welcome.

## Documentation
| Document | What's in it |
|---|---|
| [Flow profiling](docs/flow-profiling.md) | Parts, wiring, first tests, minimum pump power |
| [Using flow profiling](docs/using.md) | Shots, the web page, profiles and recipe syntax, the scale, estimated pressure, history, troubleshooting |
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
| [ESPHome web server frontend](https://github.com/esphome/esphome-webserver) | The device's web page, which `web/page.js` adds to | MIT |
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
