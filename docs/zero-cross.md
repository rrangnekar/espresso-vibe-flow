# How the zero-cross pulses work

> ⚠️ **Use at your own risk.** Measuring these involves a machine on mains voltage. The authors are not
> responsible or liable for any damage, loss, injury or other incident. See [DISCLAIMER.md](../DISCLAIMER.md).

The ESP32's only input from the machine is the dimmer's zero-cross (Z-C) output. Shot detection,
the pre-infusion handover, steam and hot water all come from reading that one signal.

![Zero-cross pulses, PSM and pump power](zero-cross-waveforms.svg)

## Where the signal comes from
The dimmer's L-IN is connected to the machine's switched pump wire, not to raw mains. When the
machine calls the pump, the dimmer's opto-coupler gives a short pulse around each zero crossing.
When it doesn't, the line should be quiet, although some pump switches leak enough current at idle
to trigger the opto anyway.

The firmware watches both edges of every pulse. The leading edge is the cycle clock, and once per mains
cycle the ESP32 decides whether to pass that cycle to the pump, which is pulse-skip modulation
(PSM). The trailing edge gives the pulse width, and the width is what tells real mains apart from
leakage.

## Reading the width
| Pulse | Meaning |
|---|---|
| Narrow (up to `zc_full_width_max`) and one per cycle | Full power |
| Inside the valid window (`zc_valid_width_min` to `zc_valid_width_max`) | Real mains in some other pattern, such as the machine's pre-infusion |
| Wider than the window | Idle leakage, ignored |
| Narrower than the window | A glitch, ignored |

## Is the pump being called?
While the machine is in control (passthrough), the pump counts as called after `shot_start_pulses`
valid pulses in a row. A single stray pulse, which a flash write can cause, isn't enough.

Once the ESP32 is in control, only full-power pulses count. A skipped cycle can't latch the
machine's switch, so it shows up as a leakage-like pulse even mid-shot. That's also why the
firmware passes one cycle every 0.5 s at power 0: without it, a running shot would look idle.

## From pulses to shots
A shot starts when the pump is called, which also tares the scale and starts the timer. It ends
once there has been no call for *Shot end delay* (2 s). A new call within `shot_restart_lockout_ms`
is ignored, which hides the short burst some machines produce after a shot.

In Auto-detect, the ESP32 takes over once full-power pulses have been steady for *Handover time*.
Fixed time takes over after a set number of seconds, and Off runs the profile from the first stroke.

Before any handover, each pump session is also checked for steam and hot water. If the pump stops
for longer than `steam_gap_ms` and then starts again, it's steam. If steady full power arrives
almost at once, without a pre-infusion pattern first, it's hot water. Either way the session is
passed through untouched.

The *Line pulses per second* sensor should read 0 at idle. For the raw numbers, turn on *Zero-cross
logging* and watch the `zcdiag` log lines, which show edges, valid and full-power pulses and their
widths once a second.

## The Breville Bambino
| State | Pulses/s | Width | What it means |
|---|---|---|---|
| Idle | ~55 | ~9.6 ms | Leakage through the pump switch, ignored |
| Pre-infusion | 120 | 4.6 → 1.5 ms | About 8 s at the start of every shot |
| Full power | 60 | ~0.5 ms | The pump running every cycle |
| Manual shot (button held) | 120 | ~2.6 ms | Its manual pre-infusion, capped at about 6.5 s |
| Steam | bursts of ~8, about 1 s apart | ~0.5 ms | Recognised by the gaps |
| Hot water | 60 at once | ~0.5 ms | No pre-infusion first |
| Just after a shot | 120 for ~1.5 s | ~3 ms | Covered by the 3 s restart lockout |
| Idle with the dimmer's TRIAC held off | 120 | ~2.9 ms | Looks like a call. The firmware never holds it off |

A Bambino shot goes like this. You press the button and 120 pulses/s arrive with a narrowing width,
so *Shot running* turns on. About 8 s later the pulses drop to 60/s and narrow to about 0.5 ms. Once
that has been steady for *Handover time*, the ESP32 takes over and runs the profile. When you press
the button again, the full-power pulses stop, and 2 s later the shot is logged.

Because the Bambino's switch leaks at idle, the line is never quiet. Counting pulses alone would
leave *Shot running* stuck on, so the machine file sets a valid window of 0.25 to 6 ms (below the
~9.6 ms leakage) and a full-power limit of 1.2 ms. More measurements are in the
[Bambino notes](machines/breville-bambino.md).
