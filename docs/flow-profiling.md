# Flow profiling

> ⚠️ **Mains voltage. Use at your own risk.** Unplug the machine before opening it. See
> [DISCLAIMER.md](../DISCLAIMER.md).

For machines with a vibratory (Ulka-style) pump. A dimmer in series with the pump passes or blocks
whole mains cycles. The features, all optional:

| Feature | Adds | Needs |
|---|---|---|
| `flow.yaml` | Shot profiles, pre-infusion handover, steam and hot-water detection | |
| `scale.yaml` | Bluetooth scale: live weight and flow, tare button. Works without a dimmer too | |
| `shot-weight.yaml` | Automatic tare, weight and flow triggers, grams, estimated pressure | `flow.yaml`, `scale.yaml` |
| `history.yaml` | Shot history and live chart | `flow.yaml` |

How to use it from day to day is in [Using flow profiling](using.md).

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

**Enclosure:** a 3D-printable box for the dimmer and the ESP32 is included in [`enclosure/`](../enclosure/)
(STLs, printing and fitting guide). It holds Ideal In-Sure push-in connectors for the splices in
place of lever connectors, and has its own short parts list.

## Wiring
![Wiring diagram](flow-profiling-wiring.svg)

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

## Testing and first setup
1. Start on the desk, without mains or the dimmer. Flash the ESP32 with `firmware/bench.yaml`,
   which simulates a machine, then jumper GPIO25 to GPIO18 and connect the LED with its resistor
   from GPIO19 to GND. Press *SIM: pull a shot* on its web page and watch the LED and the Live shot
   chart. Flash your own device file before connecting the dimmer.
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

   If the machine shows an error during a profile, the minimum is too low and it must be raised a few
   percent. Recalibrate after a big change of basket or grind.

## Why shots aren't stopped automatically
The dimmer could cut the pump completely, say at a target weight, and the flow does stop cleanly.
The machine controller doesn't know that, and keeps waiting for a shot volume that never arrives. On the Bambino, ending the shot after a cut makes the 1-cup and 2-cup buttons flash an error. It clears by
itself on a button press, it's unclear what repeated cuts do to the thermojet heater, which keeps heating even when there is no water flow.

So as a precaution the pump is never stopped. Weight and flow triggers only move a profile to its
next step, and the last step runs until you stop the shot with the machine's button or when the machine
reaches its own volumetric target. Even at its lowest setting the firmware lets one pump stroke through every
0.5 s, so the machine always sees a running shot.
