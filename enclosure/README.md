# EspressoVibeFlow enclosure

> ⚠️ **Use at your own risk.** This involves mains voltage. The authors are not responsible or liable
> for any damage, loss, injury or other incident arising from its use. See [DISCLAIMER.md](../DISCLAIMER.md).

A freestanding, 3D-printed box for the RobotDyn dimmer and the ESP32-DevKitC, made to sit beside
the machine. It's about 148 × 67 × 53 mm (the lid overhangs to 151 × 70 mm). Every part fits a
180 mm bed (e.g. Bambu A1 mini), and there are no screws: the boards, the splices and the lid all
press in or clip in.

![Closed box](render_closed_front.png)

| Open | Closed |
|---|---|
| ![Open, with the boards and wiring](enclosure_spin_open.gif) | ![Closed](enclosure_spin_closed.gif) |

## Files
| File | What |
|---|---|
| `stl_base.stl` | Base: the mains side (dimmer, splices, snubber) and the ESP32 side, with a barrier wall between them |
| `stl_lid.stl` | Lid: a flat plate with easy-wipe flutes and the raised project name |
| `stl_bridge.stl` | Bridge: a bar across the mains side, over the dimmer, carrying the neutral splice |
| `render_closed_front.png`, `render_closed_back.png` | The closed box from the front and the back |
| `enclosure_spin_open.gif`, `enclosure_spin_closed.gif` | Turntables, open (with the boards and wiring) and closed |

## Printing (PLA)
- 0.2 mm layers, 4 walls, 20 % infill, **no supports** for any part.
- **Base:** open side up, as exported. Print at 220–225 °C with the part-cooling fan at or below
  60 %: the clips bend across the layers, and hotter layers bond better.
- **Lid:** as exported, **top up**, on its flat underside. Print it in **white or natural PLA**: the
  lid is thinned to 0.8 mm over each board, so the power LEDs glow through.
- **Bridge:** as exported, plate down.

## What else you need
- **Splices: Ideal In-Sure push-in connectors** (lever connectors such as WAGO 221 don't fit the
  holders). Check they're rated for your wire; stranded wire usually needs bootlace ferrules.
  - Neutral: a **5-port** with the snubber (4 wires), or a 3-port without it.
  - Pump live: a **3-port**, only with the snubber.
- **Mains wire:** 14 AWG, up to 4.2 mm over the insulation (silicone and PVC both fit), for the
  4 wires from the machine and the short leads inside.
- **Snubber module** (optional, recommended), 100 Ω + 100 nF X2, and 1 small cable tie (up to 4 mm wide).
- **4 female-female Dupont jumpers**, 15–20 cm.
- **4 stick-on rubber feet**, 10 mm, in the recesses under the base (leave the weep holes clear).

## Fitting the parts
**Dimmer.** It sits on 4 posts whose Ø3 mm pins go through its mounting holes: drop it on, terminal
block towards the wire entry. No force is needed to fit it or lift it off.

**Bridge.** It rests on ledges on the front and back walls and clicks under 4 small clips. It sits
1 mm above the dimmer's heatsink, so the dimmer can't come off its pins once the bridge is in. Lift
the bridge out to reach the dimmer's screw terminals.

**Neutral splice.** It slides into the tunnel on top of the bridge from the open end, ports facing
the wire entry. The strap over the tunnel keeps wire tension from pushing it into the lid.

**Snubber.** It sits in the pocket against the front wall, held by a cable tie through the slot in
its bed. Its two leads pass through the window in the pocket's end wall and under the bar above
it, then into the snubber's screw terminals, so a tug on a lead can't pull it out of a terminal.

**Pump-live splice** (with the snubber). It stands upright in the open socket next to the snubber,
ports up.

**ESP32.** It sits pins down, 33 mm above the floor, with the antenna towards the front wall and
the USB end at the back wall. Push the jumpers onto its pins from below; their housings stand on
ledges either side of a central spine, and the wires bend out underneath. Press the board down
between the 4 side clips until it clicks under their hooks. The USB opening (18 × 13 mm) takes bulky
plugs.

**Jumpers.** They run through the slot in the barrier wall to the dimmer's logic pins:
3V3 → VCC, GND → GND, GPIO18 → Z-C, GPIO19 → DIM.

**Lid.** A rim on every wall top fits into a groove in the lid's underside, so the lid can't slide,
and 6 pins on the inside corners press into holes in it to hold it on. To open it, catch its edge
at one of the finger scoops on the front wall and lift.

## Wiring inside
The 4 wires from the machine come in side by side through the slot in the end wall, under a small
drip hood. **One wire per screw terminal**; every other joint is in a splice.

| Point | Wires |
|---|---|
| Dimmer L-IN | Machine wire A |
| Dimmer L-OUT | With the snubber: one lead to the pump-live splice. Without it: pump wire A |
| Dimmer N | One lead to the neutral splice |
| Neutral splice | Machine wire B, pump wire B, dimmer N, snubber lead 2 |
| Pump-live splice | Dimmer L-OUT, pump wire A, snubber lead 1 |

The snubber sits across the pump (one lead in each splice) and has no polarity. Go by the dimmer's
silkscreen: L-IN and L-OUT aren't interchangeable. After fitting a snubber, recheck the zero-cross
patterns with *Zero-cross logging* (see [the zero-cross notes](../docs/zero-cross.md)).

There's no strain relief inside the box: fix the cable from the machine to something solid
outside it, and protect the four wires with a sleeve or use a 4-core cord.

## Splashes and heat
The box isn't waterproof, but splashes from refilling the tank should stay out:
- The lid overhangs the walls, so water running off the top drips outside the box.
- The vents are louvered slots that climb 45° into the box, so water running down a wall can't flow
  in. The lowest start 8 mm above the inside floor.
- A drip hood shields the wire entry, and 3 weep holes in the floor drain anything that gets in.
- Let both cables dip below their openings (a drip loop) before they come up to the box.

The dimmer dissipates about 0.5–1 W at Ulka pump current and the ESP32 about 0.5 W, which the vents
handle. PLA softens at about 55–60 °C: keep the box off the cup tray and away from the steam wand.

## Before printing, check
- **Solder under the dimmer:** the bridge's 1 mm gap assumes the solder joints stand 2 mm below its
  board, and the heatsink top 27 mm above the solder tips.
- **ESP32 headers:** the board height assumes about 9 mm of each header below the board and a 14 mm
  total height.
- **Wire:** 14 AWG up to 4.2 mm over the insulation.

## Safety
- Unplug the machine before opening the box or the machine.
- If water ever gets inside, unplug the machine and let the box dry before using it again.
