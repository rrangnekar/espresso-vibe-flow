// Host test for the profile import (Decent and GaggiMate -> recipe), using the converter block of
// web/profiles.js itself.   node tests/convert_test.js
// The profiles below are small examples written for this test in each format's shape.
"use strict";
const fs = require("fs");
const path = require("path");
const src = fs.readFileSync(path.join(__dirname, "../web/profiles.js"), "utf8");
const block = src.slice(src.indexOf("// ---- converter start"), src.indexOf("// ---- converter end"));
const mod = { exports: {} };
new Function("module", block)(mod);
const convert = mod.exports;

let failed = 0;
function check(name, got, want) {
  if (got !== want) {
    failed++;
    console.log("FAIL " + name + "\n  got:  " + got + "\n  want: " + want);
  }
}
const has = (notes, text) => notes.some((n) => n.indexOf(text) >= 0);

// Decent: numbers as strings, pressure and flow steps, smooth transitions, exits, shot targets.
const decent = {
  title: "Test lever", target_weight: "36", target_volume: "0", version: "2",
  steps: [
    { name: "preinfusion", pump: "flow", flow: "4.0", pressure: "1", transition: "fast", seconds: "20",
      temperature: "93", volume: "0", weight: "0", exit: { type: "pressure", condition: "over", value: "4" } },
    { name: "rise", pump: "pressure", pressure: "9.0", flow: "", transition: "smooth", seconds: "4",
      temperature: "93", volume: "0", weight: "0" },
    { name: "hold 9 bar", pump: "pressure", pressure: "9", transition: "fast", seconds: "10", volume: "0",
      weight: "0", exit: { type: "flow", condition: "over", value: "2.5" } },
    { name: "soft", pump: "flow", flow: "1.0", transition: "fast", seconds: "6", volume: "0", weight: "5" },
    { name: "decline", pump: "pressure", pressure: "6", transition: "smooth", seconds: "30", volume: "0",
      weight: "0", limiter: { value: "3", range: "0.6" } },
  ],
};
let r = convert(decent);
check("decent recipe", r.recipe, "rise 4s 100; hold bar 10s 100 until 2.5g/s; soft 6s 50 until +5g; decline 30s 50-67");
check("decent name", r.name, "Test lever");
check("decent stop note", has(r.notes, "stop at 36 g"), true);
check("decent temp note", has(r.notes, "Temperatures"), true);
check("decent limit note", has(r.notes, "limits"), true);
r = convert(decent, { skipPreinfusion: false });
check("decent keep PI (waits for a pressure: capped)", r.recipe.split("; ")[0], "preinfusion 15s 100");
check("decent cap note", has(r.notes, "at most 15 s"), true);
check("decent pressure exit note", has(r.notes, "Exits on pressure"), true);

// Decent's older .tcl format (advanced profile), with a trailing pause that must be dropped.
const tcl = [
  "advanced_shot {{exit_if 1 flow 4 volume 100 transition fast name {slow infuse} pressure 1 sensor coffee pump flow " +
    "exit_type pressure_over exit_pressure_over 3 seconds 30 temperature 92} " +
    "{exit_if 0 volume 100 transition smooth name rise pressure 9 sensor coffee pump pressure seconds 4 weight 0} " +
    "{exit_if 1 volume 100 transition fast name hold pressure 9 pump pressure exit_type flow_over exit_flow_over 2.2 seconds 20} " +
    "{exit_if 0 volume 100 transition smooth name decline pressure 4.5 pump pressure seconds 25} " +
    "{exit_if 0 volume 100 transition fast name {temp reset} pressure 0 pump pressure seconds 2}}",
  "author Someone",
  "settings_profile_type settings_2c",
  "final_desired_shot_weight_advanced 40",
  "profile_title {Tcl test}",
].join("\n");
r = convert(tcl, { skipPreinfusion: false });
check("tcl name", r.name, "Tcl test");
check("tcl recipe", r.recipe, "slow infuse 15s 100; rise 4s 100; hold 20s 100 until 2.2g/s; decline 25s 100-50");
check("tcl stop note", has(r.notes, "stop at 40 g"), true);
check("tcl skip PI", convert(tcl).recipe, "rise 4s 100; hold 20s 100 until 2.2g/s; decline 25s 100-50");

// GaggiMate: pump objects, a linear transition shorter than the phase, weight and flow targets.
const gm = {
  label: "Test GM", type: "pro", description: "", temperature: 93, dose: 18,
  phases: [
    { name: "Bloom", phase: "preinfusion", valve: 1, duration: 8, pump: { target: "flow", pressure: 0, flow: 1 },
      targets: [{ type: "volumetric", operator: "gte", value: 36 }] },
    { name: "Ramp up", phase: "brew", valve: 1, duration: 10,
      transition: { type: "linear", duration: 4, adaptive: false },
      pump: { target: "pressure", pressure: 9, flow: 0 },
      targets: [{ type: "flow", operator: "gte", value: 2 }, { type: "volumetric", operator: "gte", value: 36 }] },
    { name: "Taper", phase: "brew", valve: 1, duration: 20, pump: { target: "pressure", pressure: 4.5, flow: 0 },
      targets: [{ type: "volumetric", operator: "gte", value: 36 }, { type: "pressure", operator: "lte", value: 2 }] },
  ],
};
r = convert(gm, { skipPreinfusion: false });
check("gm recipe", r.recipe, "Bloom 8s 50; Ramp up 4s 50-100; Ramp up 6s 100 until 2g/s; Taper 50");
check("gm stop note", has(r.notes, "stop at 36 g"), true);
check("gm pressure note", has(r.notes, "Stops on pressure"), true);
r = convert(gm);
check("gm skip PI", r.recipe, "Ramp up 10s 100 until 2g/s; Taper 50");

// Long step names shrink to fit 255 characters; names never end in a number the parser could take
// for a time.
const many = { title: "Many", steps: [] };
for (let i = 0; i < 14; i++)
  many.steps.push({ name: "A rather long step name " + i, pump: "pressure", pressure: String(i % 9 + 1),
                    transition: "fast", seconds: "3" });
r = convert(many);
check("long fits", r.recipe.length <= 255, true);
check("no number names", /[^;]* \d+ \d+s/.test(r.recipe), false);

// Long names lose bracketed parts first, then cut at a word; mybrewfolio wraps a profile in "profile".
const wrapped = { profile: { label: "Direct Lever [Automatic Pro] v3.6", type: "pro", phases: [
  { name: "Ramp to 9 bar", phase: "brew", duration: 10, transition: { type: "ease-out", duration: 7 },
    pump: { target: "pressure", pressure: 9, flow: 0 } },
  { name: "Decline", phase: "brew", duration: 30, pump: { target: "pressure", pressure: 6, flow: 0 } }] } };
r = convert(wrapped);
check("wrapped name", r.name, "Direct Lever v3.6");
check("ramp joins its hold", r.recipe, "Ramp to bar 10s 100; Decline 67");
check("word cut", convert({ title: "SEY Cafe Turbo with auto pressure bleed",
  steps: [{ name: "x", pump: "pressure", pressure: "9", seconds: "5" }] }).name, "SEY Cafe Turbo with auto");

// The full-power reference points can be changed.
r = convert(decent, { fullBar: 10, fullFlow: 1 });
check("custom reference", r.recipe, "rise 4s 90; hold bar 10s 90 until 2.5g/s; soft 6s 100 until +5g; decline 30s 100-60");
check("custom reference note", has(r.notes, "10 bar or 1 ml/s"), true);
check("defaults again", convert(decent).recipe.indexOf("soft 6s 50") >= 0, true);

check("not a profile", convert({ hello: 1 }).error, "Not a Decent or GaggiMate profile");
check("bad input", convert("x").error, "Not a profile file");

console.log(failed ? failed + " failed" : "all passed");
process.exit(failed ? 1 : 0);
