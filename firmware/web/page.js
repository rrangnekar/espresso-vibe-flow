// EspressoVibeFlow: the web page's title and layout on every build (web_server v3, `js_include`),
// the same on every machine. Extra boxes, with the feature they need:
//  - Live shot (history.yaml): pump power, scale flow, estimated pressure and temperature against shot
//    time, whichever the build measures, drawn from the page's own event stream (no extra requests).
//    Placed at the top, above the "Shot" section.
//  - Shot history (history.yaml): the last 20 shots (/shots.json; shot_log component). Placed right after the
//    "Shot" section inside ESPHome's entity table (its shadow DOM). Falls back to the end of the
//    page if that structure ever changes.
//  - Under Profile recipe (flow.yaml, Profile section): the selected profile's graph and step table
//    (pump power vs time from the button press; /profiles.json + a few entity states)
//  - Recipe syntax (flow.yaml, end of the page): how recipes are written
(function () {
  "use strict";
  // ---- converter start: Decent / GaggiMate profile -> recipe (also loaded by tests/convert_test.js) ----
  // Only the shape of the profile is used: pressure and flow targets become pump power, smooth or
  // linear transitions become ramps, weight and flow exits become triggers. Anything the pump can't
  // do (temperature, pressure limits, volume, stopping the shot) is left out and listed in notes.
  var EVFConvert = (function () {
    // Reference points: a pressure or flow target this high (or higher) = full power. Not measured:
    // typical espresso values (about 9 bar, about 2 ml/s at full power). The import lets you change them.
    var FULL_BAR = 9, FULL_FLOW = 2;
    var WAIT_MAX = 15;   // a step that waited for a pressure (which can't be read) runs at most this long
    var PI_NAME = /infus|fill|^pi\b/i;
    function num(v) { var x = parseFloat(v); return isFinite(x) ? x : 0; }
    function clamp(x) { return Math.max(1, Math.min(100, Math.round(x))); }
    function fromBar(p) { return p <= 0 ? 0 : clamp(p / FULL_BAR * 100); }
    function fromFlow(f) { return f <= 0 ? 0 : clamp(f / FULL_FLOW * 100); }
    function f1(x) { return String(Math.round(x * 10) / 10); }
    function cleanName(s) {
      return String(s || "").replace(/[;\x00-\x1f]/g, " ").split(/\s+/).filter(function (w) {
        return w && !/^[\d.+<-]/.test(w) && !/^(until|max)$/i.test(w);
      }).join(" ");
    }

    function decent(j, notes) {
      var out = [], prev = null, seen = {};
      function once(k, msg) { if (!seen[k]) { seen[k] = 1; notes.push(msg); } }
      j.steps.forEach(function (s, i) {
        var name = s.name || "Step " + (i + 1), secs = num(s.seconds), target;
        if (s.pump === "flow") target = fromFlow(num(s.flow));
        else if (s.pump === "pressure") target = fromBar(num(s.pressure));
        else { target = prev === null ? 100 : prev; once("pump" + s.pump, "\"" + name + "\": " + s.pump + " steps aren't supported, kept at the previous power"); }
        if (!(secs > 0)) { once("zero", "Steps with no time are left out"); return; }
        var st = { name: name, t: secs, a: target, b: target, trig: "", pi: PI_NAME.test(name) };
        if (s.transition === "smooth" && prev !== null) { st.a = prev; st.fromPrev = true; }
        var ex = s.exit, w = num(s.weight);
        if (ex && ex.type === "flow" && num(ex.value) > 0)
          st.trig = (ex.condition === "under" ? "<" : "") + f1(num(ex.value)) + "g/s";
        else if (ex && ex.type) {
          once("exit" + ex.type, "Exits on " + ex.type + " are left out");
          if (st.t > WAIT_MAX) { st.t = WAIT_MAX; st.waited = true; }
        }
        if (w > 0) {
          if (st.trig) once("two", "Where a step has two exits, only one is kept");
          else st.trig = "+" + f1(w) + "g";
        }
        if (s.limiter && num(s.limiter.value) > 0) once("lim", "Pressure and flow limits are left out");
        if (num(s.temperature) > 0) once("temp", "Temperatures are left out");
        out.push(st);
        prev = target;
      });
      if (num(j.target_weight) > 0 || num(j.target_volume) > 0)
        notes.push("Its stop at " + (num(j.target_weight) > 0 ? f1(num(j.target_weight)) + " g" : f1(num(j.target_volume)) + " ml") +
          " isn't used: the shot is never stopped automatically, so stop it yourself");
      return { name: j.title, steps: out };
    }

    function gaggimate(j, notes) {
      var out = [], prev = null, seen = {};
      function once(k, msg) { if (!seen[k]) { seen[k] = 1; notes.push(msg); } }
      if (j.utility) notes.push("This is a utility profile (flush or backflush), not a shot");
      j.phases.forEach(function (ph, i) {
        var name = ph.name || "Phase " + (i + 1), dur = num(ph.duration), target, pump = ph.pump;
        if (typeof pump === "number" || typeof pump === "string") target = num(pump) <= 0 ? 0 : clamp(num(pump));
        else if (pump && pump.target === "flow") {
          target = num(pump.flow) < 0 ? (prev === null ? 100 : prev) : fromFlow(num(pump.flow));
          if (num(pump.pressure) > 0) once("lim", "Pressure and flow limits are left out");
        } else if (pump) {
          target = num(pump.pressure) < 0 ? (prev === null ? 100 : prev) : fromBar(num(pump.pressure));
          if (num(pump.flow) > 0) once("lim", "Pressure and flow limits are left out");
        } else target = 100;
        if (!(dur > 0)) { once("zero", "Phases with no time are left out"); return; }
        var trig = "";
        (ph.targets || []).forEach(function (tg) {
          var v = num(tg.value), op = tg.operator || "gte", t = "";
          if ((tg.type === "volumetric" || tg.type === "weight") && op === "gte" && v > 0) t = f1(v) + "g";
          else if (tg.type === "ratio" && op === "gte" && v > 0 && num(j.dose) > 0) t = f1(v * num(j.dose)) + "g";
          else if (tg.type === "flow" && v > 0) t = (op === "lte" ? "<" : "") + f1(v) + "g/s";
          else { once("tg" + tg.type, "Stops on " + tg.type + " are left out (the phase runs its time)"); return; }
          if (!trig) trig = t; else once("two", "Where a phase has several stops, only one is kept");
        });
        if (num(ph.temperature) > 0 || num(j.temperature) > 0) once("temp", "Temperatures are left out");
        var pi = ph.phase === "preinfusion", tr = ph.transition || {}, rd = num(tr.duration);
        var start = prev === null ? target : prev;
        if (tr.type && tr.type !== "instant" && rd > 0 && start !== target) {
          if (rd >= dur) out.push({ name: name, t: dur, a: start, b: target, trig: trig, pi: pi, fromPrev: true });
          else {
            out.push({ name: name, t: rd, a: start, b: target, trig: "", pi: pi, fromPrev: true });
            out.push({ name: name, t: dur - rd, a: target, b: target, trig: trig, pi: pi });
          }
        } else out.push({ name: name, t: dur, a: target, b: target, trig: trig, pi: pi });
        prev = target;
      });
      // A weight target on the last phase (often repeated on every phase) is the shot's stop weight.
      var stopW = out.length && /^[\d.]+g$/.test(out[out.length - 1].trig) ? out[out.length - 1].trig : "";
      if (stopW) {
        out.forEach(function (s) { if (s.trig === stopW) s.trig = ""; });
        notes.push("Its stop at " + stopW.replace("g", " g") + " isn't used: the shot is never stopped automatically, so stop it yourself");
      }
      return { name: j.label, steps: out };
    }

    // Decent's older .tcl profiles: a Tcl list of keys and values; advanced profiles list their steps
    // under advanced_shot. Turned into the JSON (v2) shape that decent() reads.
    function tclList(s) {
      var out = [], i = 0, n = s.length;
      while (i < n) {
        while (i < n && /\s/.test(s[i])) i++;
        if (i >= n) break;
        var w = "";
        if (s[i] === "{") {
          var depth = 1; i++;
          while (i < n && depth) {
            if (s[i] === "\\" && i + 1 < n) { w += s[i] + s[i + 1]; i += 2; continue; }
            if (s[i] === "{") depth++;
            else if (s[i] === "}" && --depth === 0) { i++; break; }
            w += s[i++];
          }
        } else if (s[i] === '"') {
          i++;
          while (i < n && s[i] !== '"') { if (s[i] === "\\") i++; w += s[i++]; }
          i++;
        } else {
          while (i < n && !/\s/.test(s[i])) w += s[i++];
        }
        out.push(w);
      }
      return out;
    }
    function tclDict(s) {
      var l = tclList(s), d = {};
      for (var k = 0; k + 1 < l.length; k += 2) d[l[k]] = l[k + 1];
      return d;
    }
    function fromTcl(text, notes) {
      var t = tclDict(text), type = t.settings_profile_type || "";
      var j = { title: t.profile_title, steps: [], target_volume: 0,
                target_weight: /2c/.test(type) ? t.final_desired_shot_weight_advanced : t.final_desired_shot_weight };
      if (/2c/.test(type)) {
        j.steps = tclList(t.advanced_shot || "").map(function (raw) {
          var s = tclDict(raw), st = { name: s.name, pump: s.pump, transition: s.transition, pressure: s.pressure,
            flow: s.flow, seconds: s.seconds, weight: s.weight, temperature: s.temperature };
          if (s.exit_if === "1" && s.exit_type) {
            var p = s.exit_type.split("_");
            st.exit = { type: p[0], condition: p[1], value: s["exit_" + s.exit_type] };
          }
          if (num(s.max_flow_or_pressure) > 0) st.limiter = { value: s.max_flow_or_pressure };
          return st;
        });
      } else if (type === "settings_2a" || type === "settings_2b") {
        // Simple pressure (2a) or flow (2b) profile: pre-infusion, hold, then a decline.
        var flow = type === "settings_2b";
        j.steps = [
          { name: "preinfusion", pump: "flow", flow: t.preinfusion_flow_rate, seconds: t.preinfusion_time, transition: "fast",
            exit: { type: "pressure", condition: "over", value: t.preinfusion_stop_pressure } },
          flow ? { name: "hold", pump: "flow", flow: t.flow_profile_hold, seconds: t.flow_profile_hold_time, transition: "fast" }
               : { name: "hold", pump: "pressure", pressure: t.espresso_pressure, seconds: t.espresso_hold_time, transition: "fast" },
          flow ? { name: "decline", pump: "flow", flow: t.flow_profile_decline, seconds: t.flow_profile_decline_time, transition: "smooth" }
               : { name: "decline", pump: "pressure", pressure: t.pressure_end, seconds: t.espresso_decline_time, transition: "smooth" },
        ];
      }
      if (num(t.espresso_temperature) > 0) j.steps.forEach(function (s) { s.temperature = s.temperature || t.espresso_temperature; });
      return j;
    }

    // Names are at most 32 characters: drop [..] and (..) parts first, then cut at a word.
    function profileName(raw) {
      var tidy = function (s) { return s.replace(/\s+/g, " ").trim(); };
      var name = tidy(String(raw || "").replace(/[\x00-\x1f]/g, " "));
      if (name.length > 32) name = tidy(name.replace(/\[[^\]]*\]|\([^)]*\)/g, " ")) || name;
      if (name.length > 32) name = name.slice(0, 33).replace(/\s+\S*$/, "") || name.slice(0, 32);
      return tidy(name.slice(0, 32)) || "Imported";
    }

    function write(steps, nameLen) {
      return steps.map(function (s, i) {
        var name = cleanName(s.name);
        if (name.length > nameLen) {  // cut at a word if possible
          var cut = name.slice(0, nameLen + 1), sp = cut.lastIndexOf(" ");
          name = (sp > nameLen / 2 ? cut.slice(0, sp) : name.slice(0, nameLen)).trim();
        }
        var pw = s.a === s.b ? String(s.a) : s.a + "-" + s.b;
        var last = i === steps.length - 1;
        var time = last && s.a === s.b ? "" : f1(s.t) + "s ";
        return (name ? name + " " : "") + time + pw + (s.trig ? " until " + s.trig : "");
      }).join("; ");
    }

    /// j: the profile file's text (Decent .json or .tcl, GaggiMate .json) or parsed JSON.
    /// opts.fullBar, opts.fullFlow (defaults 9 and 2): the targets that count as full power.
    /// opts.skipPreinfusion (default true) leaves out its pre-infusion steps, since the machine runs
    /// its own before the handover. Returns {name, recipe, notes} or {error}.
    return function (j, opts) {
      opts = opts || {};
      FULL_BAR = opts.fullBar > 0 ? +opts.fullBar : 9;
      FULL_FLOW = opts.fullFlow > 0 ? +opts.fullFlow : 2;
      if (typeof j === "string") {
        var text = j;
        try { j = JSON.parse(text); } catch (e) {
          j = /advanced_shot|settings_profile_type/.test(text) ? fromTcl(text) : null;
        }
      }
      if (opts.skipPreinfusion === undefined) opts.skipPreinfusion = true;
      var notes = [], r;
      if (j && j.profile && typeof j.profile === "object" && !j.steps && !j.phases) j = j.profile;  // shared wrapped
      if (!j || typeof j !== "object") return { error: "Not a profile file" };
      if (Array.isArray(j.steps)) r = decent(j, notes);
      else if (Array.isArray(j.phases)) r = gaggimate(j, notes);
      else return { error: "Not a Decent or GaggiMate profile" };
      var steps = r.steps;
      if (opts.skipPreinfusion) {
        var n = steps.length;
        steps = steps.filter(function (s) { return !s.pi; });
        if (steps.length < n) {
          notes.push("Its pre-infusion steps are left out (the machine runs its own)");
          // A first ramp that started from a removed step starts at its target instead.
          if (steps.length && steps[0].fromPrev) steps[0].a = steps[0].b;
        }
      }
      // The last step holds until the shot is stopped, so a trailing pause would leave the pump off.
      while (steps.length > 1 && steps[steps.length - 1].b === 0) steps.pop();
      if (!steps.length) return { error: "No steps that can be converted" };
      // A ramp that became a hold (its start was left out) joins the hold that follows it.
      steps = steps.reduce(function (out, s) {
        var p = out[out.length - 1];
        if (p && p.name === s.name && !p.trig && p.a === p.b && s.a === s.b && p.b === s.b) {
          p.t += s.t; p.trig = s.trig; p.waited = p.waited || s.waited;
        } else out.push(s);
        return out;
      }, []);
      if (steps.some(function (s, i) { return s.waited && i < steps.length - 1; }))
        notes.push("Steps that waited for a pressure run at most " + WAIT_MAX + " s");
      var last = steps[steps.length - 1];
      if (last.trig) { notes.push("The last step's trigger is left out: it holds until you stop the shot"); last.trig = ""; }
      notes.unshift("Power: " + FULL_BAR + " bar or " + FULL_FLOW + " ml/s = 100, lower targets scaled down from there");
      var recipe = "";
      [16, 10, 6, 0].some(function (len) { recipe = write(steps, len); return recipe.length <= 255; });
      if (recipe.length > 255)
        return { error: "Its " + steps.length + " steps don't fit in a recipe (255 characters). Profiles that scan through many flow steps can't be imported" };
      return { name: profileName(r.name), recipe: recipe, notes: notes };
    };
  })();
  if (typeof module !== "undefined" && module.exports) module.exports = EVFConvert;
  // ---- converter end ----
  var ID = "bp-profiles";
  var SHOTS_ID = "bp-shots";
  var LIVE_ID = "bp-live";
  var HISTORY_AFTER = "Shot";  // ESPHome section the history box follows
  var HOLD_S = 8;        // how much of the "last step holds" tail to draw
  var PROJECT = "EspressoVibeFlow";
  var ACTIVE = "";  // the selected profile's name (/profiles.json, then the page's event stream)
  var REC = "";     // its recommendation, e.g. "medium 1:2 18g/36g" (same sources)
  var FLUSH = "";   // a pending Flush goes back to this profile after the next shot (/profiles.json)
  var HISTORY = false;  // the build has features/history.yaml (/profiles.json): show the chart and history boxes
  var MACHINE = "Machine";  // espresso machine name, from the device's friendly name "<project> <machine>"
  var PROFILES = true;  // false without features/flow.yaml
  var SHOTS = true;     // false when the build has neither profiles nor history: nothing to fetch
  var HEATER = "";   // Heater status, the subheading of a build without profiles

  // Same styles for both boxes: added to the page and to ESPHome's entity-table shadow root.
  var BOX = "bp-box";
  function cssText() {
    var b = "." + BOX;
    return (
      // light-dark() follows the page's color-scheme, which ESPHome's light/dark toggle sets (not only the OS's).
      b + "{--bg:light-dark(#fff,#1c1c1e);--fg:light-dark(#1d1d1f,#f2f2f7);--mut:light-dark(#6e6e73,#98989d);" +
      "--line:light-dark(#e3e3e8,#38383a);--card:light-dark(#fafafa,#242426);--acc:light-dark(#2a6fdb,#6ea0ff);" +
      "--pi:light-dark(#f3efe6,#2f2c26);--hold:light-dark(#eaf0fa,#232c3d);" +
      "font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;color:var(--fg);max-width:1100px;margin:24px auto;padding:0 12px;font-size:13px}" +
      b + " details{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:12px 16px;margin:10px 0}" +
      b + " summary{cursor:pointer;font-weight:600;font-size:15px;display:flex;align-items:baseline;gap:8px;list-style:none}" +
      b + " summary::-webkit-details-marker{display:none}" +
      b + " summary:before{content:'▸';color:var(--mut);font-size:11px;transition:transform .15s}" +
      b + " details[open]>summary:before{transform:rotate(90deg)}" +
      b + " .meta{margin-left:auto;font-weight:400;font-size:12px;color:var(--mut)}" +
      b + " .mut{color:var(--mut)}" +
      b + " code{font-family:ui-monospace,SFMono-Regular,Menlo,monospace;font-size:12px}" +
      b + " .recipe{display:block;background:var(--card);border:1px solid var(--line);border-radius:6px;padding:4px 8px;margin:6px 0;color:var(--mut);white-space:normal;word-break:break-word}" +
      b + " .ref{display:grid;grid-template-columns:max-content 1fr;gap:4px 14px;margin:10px 0 2px}" +
      b + " .ref dt{color:var(--mut);font-size:11px;text-transform:uppercase;letter-spacing:.04em;padding-top:2px}" +
      b + " .ref dd{margin:0}" +
      b + " .card{background:var(--bg);border:1px solid var(--line);border-radius:10px;padding:12px}" +
      b + " .card.on{border-color:var(--acc);box-shadow:0 0 0 1px var(--acc)}" +
      b + " .card h3{margin:0;font-size:14px;font-weight:600;display:flex;align-items:center;gap:6px}" +
      b + " .pill{border-radius:10px;padding:1px 8px;font-size:10px;font-weight:600;text-transform:uppercase;letter-spacing:.04em}" +
      b + " .pill.sel{background:var(--acc);color:#fff}" +
      b + " .pill.ed{border:1px solid var(--line);color:var(--mut)}" +
      b + " h3 .restore{margin-left:auto;font-weight:400}" +
      b + " table{border-collapse:collapse;width:100%;margin-top:8px}" +
      b + " td," + b + " th{border-bottom:1px solid var(--line);padding:4px 6px;text-align:left}" +
      b + " th{color:var(--mut);font-weight:500;font-size:11px;text-transform:uppercase;letter-spacing:.04em}" +
      b + " th[title]{cursor:help}" +
      b + " tr:last-child td{border-bottom:0}" +
      b + " td.n," + b + " th.n{text-align:right;font-variant-numeric:tabular-nums}" +
      b + " svg{width:100%;height:auto;display:block;margin-top:6px}" +
      b + " svg text{fill:var(--mut);font-size:9px}" +

      b + " .hist td{overflow-wrap:break-word}" + b + " .hist th," + b + " .hist td.n{white-space:nowrap}" +
      "@media (max-width:700px){" + b + " .hist table," + b + " .hist tbody{display:block;width:100%}" +
      b + " .hist tr:first-child{display:none}" + b + " .hist tr.trace{display:block}" +
      b + " .hist tr.row{display:grid;grid-template-columns:1fr 1fr;gap:2px 12px;padding:8px 0;border-bottom:1px solid var(--line)}" +
      b + " .hist tr.row td{border:0;padding:1px 0;text-align:left}" +
      b + " .hist tr.row td:before{content:attr(data-l);display:block;color:var(--mut);font-size:10px;text-transform:uppercase;letter-spacing:.04em}" +
      b + " .hist tr.row td.wide{grid-column:1/-1}" + b + " .hist tr.trace td{display:block}}" +
      b + " .foot{display:flex;justify-content:space-between;align-items:center;margin-top:10px;font-size:12px;color:var(--mut)}" +
      b + " button{font:inherit;font-size:12px;padding:3px 10px;border-radius:6px;border:1px solid var(--line);background:var(--bg);color:var(--fg);cursor:pointer}" +
      b + " .legend{display:flex;flex-wrap:wrap;gap:4px 14px;margin-top:6px;font-size:12px}" +
      b + " .legend b{font-weight:600;font-variant-numeric:tabular-nums}" +
      b + " .sw{display:inline-block;width:10px;height:3px;border-radius:2px;margin-right:5px;vertical-align:middle}" +
      b + " .note{font-size:11px;color:var(--mut);margin-top:4px}" +
      b + " .imp{border-top:1px solid var(--line);margin-top:10px;padding-top:8px}" +
      b + " .imp h4{margin:0 0 2px;font-size:13px}" + b + " .imp p{margin:6px 0}" +
      b + " .imp .notes{margin:6px 0;padding-left:18px;color:var(--mut);font-size:12px}" +
      b + " .imp .nm{width:min(100%,260px)}" + b + " .imp .fb," + b + " .imp .ff{width:4.5em}" + b + " .err{color:#d33}" +
      b + " tr.row{cursor:pointer}" + b + " tr.row:hover td{background:var(--hold)}" + b + " tr.sel td{background:var(--hold)}" +
      b + " tr.trace td{white-space:normal;padding:4px 0 12px}" +
      b + " .hist td.stg{font-size:12px;line-height:1.35;font-variant-numeric:tabular-nums}" +
      b + " .hist td{vertical-align:top}" +
      b + " .tbox{width:100%}" +
      ".bp-wide-row>div:last-child{min-width:0}" +
      "@media (max-width:700px){.bp-wide-row{flex-wrap:wrap}.bp-wide-row>div:last-child{flex:1 1 100%;margin:6px 0 0}}" +
      "textarea.bp-recipe{box-sizing:border-box;width:100%;min-width:0;min-height:9em;resize:vertical;font:13px/1.4 ui-monospace,SFMono-Regular,Menlo,monospace;" +
      "padding:6px 8px;border-radius:6px;border:1px solid #7f7f7f55;background:transparent;color:inherit}" +
      "#" + SHOTS_ID + ",#" + LIVE_ID + "{margin:8px 0;padding:0;max-width:none}" +
      "#bp-sel{margin:0;padding:4px 12px 12px;max-width:none}#bp-sel:empty{display:none}#bp-sel svg text{font-size:11px}" +
      "#bp-pick{margin:0;padding:6px 12px 12px;max-width:none}#bp-pick:empty{display:none}" +
      b + " .picks{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:8px}" +
      b + " .pick{position:relative;text-align:left;font:inherit;text-transform:none;letter-spacing:normal;color:var(--fg);background:var(--card);border:1px solid var(--line);" +
      "border-radius:10px;padding:8px 10px 6px;cursor:pointer;display:flex;flex-direction:column;gap:2px;min-width:0}" +
      b + " .pick:hover{border-color:var(--acc)}" +
      b + " .pick .pn{font-weight:600;font-size:13px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;padding-right:4px}" +
      b + " .pick .pr{font-size:11px;line-height:1.3;color:var(--mut)}" +
      b + " .pick svg{margin-top:4px;height:26px}" +
      b + " .pick.on{background:var(--acc);border-color:var(--acc);color:#fff;box-shadow:0 0 0 3px color-mix(in srgb,var(--acc) 35%,transparent)}" +
      b + " .pick.on .pr{color:#ffffffcc}" +
      b + " .pick.wait{opacity:.6}");
  }
  function css() {
    var s = document.createElement("style");
    s.textContent = cssText();
    document.head.appendChild(s);
  }

  // The ESP32's web server has only a few sockets and the page already holds the event
  // stream, so requests go ONE AT A TIME, with retries.
  function getJSON(url, tries) {
    tries = tries === undefined ? 3 : tries;
    return fetch(url, { cache: "no-store" }).then(function (r) {
      if (!r.ok) throw new Error(url + " " + r.status);
      return r.text();
    }).then(function (t) {
      return JSON.parse(t.replace(/\bNaN\b/g, "null"));
    }).catch(function (e) {
      if (tries <= 1) throw e;
      return new Promise(function (res) { setTimeout(res, 700); }).then(function () { return getJSON(url, tries - 1); });
    });
  }
  function entity(path) {
    return getJSON("/" + path).then(function (j) { return j.value; }).catch(function () { return null; });
  }
  function esc(s) {
    return String(s).replace(/[&<>"]/g, function (c) {
      return { "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c];
    });
  }
  function fmt(x, d) { return (Math.round(x * Math.pow(10, d)) / Math.pow(10, d)).toString(); }

  // Recipe power is % of full pump power (0 off), never below Minimum pump power, as in the firmware.
  function raw(p, minp) { return p > 0 ? Math.max(minp, Math.min(p, 100)) : 0; }

  // Step labels under a graph's time axis: a row of step names, then a row of triggers (what ends the step
  // before each line), each label to the right of its dashed line. A label that would run into the one before
  // it drops to the next row. Below the axis, a line is left out where a label covers it.
  // items: [{x, name, why}], top: graph top, axis: y of the time axis, y0: where the labels start,
  // cw: width of a character, lh: row height. Returns the SVG and the y where the labels end.
  function stepLabels(items, top, axis, y0, cw, lh) {
    var rows = { name: [], why: [] }, nRows = { name: 0, why: 0 }, labs = [];
    items.forEach(function (it) {
      ["name", "why"].forEach(function (k) {
        if (!it[k]) return;
        var ends = rows[k], r = 0, w = cw * it[k].length + 6;
        while (r < 3 && ends[r] !== undefined && it.x < ends[r]) r++;
        ends[r] = it.x + w;
        nRows[k] = Math.max(nRows[k], r + 1);
        labs.push({ k: k, r: r, x: it.x, end: it.x + w, text: it[k] });
      });
    });
    var yWhy = y0 + lh * nRows.name, bottom = yWhy + lh * nRows.why;
    var band = function (l) { return (l.k === "name" ? y0 : yWhy) + lh * l.r; };
    var dash = 'style="stroke:var(--mut);stroke-dasharray:3 3;opacity:.6"', o = "";
    items.forEach(function (it) {
      o += '<line x1="' + it.x + '" x2="' + it.x + '" y1="' + top + '" y2="' + axis + '" ' + dash + "/>";
      for (var y = y0; y < bottom; y += lh) {  // one segment per label row, unless a label covers it
        var hit = labs.some(function (l) { return band(l) === y && l.x < it.x - 1 && l.end > it.x; });
        if (!hit) o += '<line x1="' + it.x + '" x2="' + it.x + '" y1="' + y + '" y2="' + (y + lh) + '" ' + dash + "/>";
      }
    });
    labs.forEach(function (l) {
      o += '<text x="' + (l.x + 3) + '" y="' + (band(l) + lh - 3) + '"' + (l.k === "why" ? ' style="fill:var(--acc)"' : "") + ">" +
        esc(l.text) + "</text>";
    });
    return { svg: o, bottom: bottom };
  }

  // W: drawing width in px (the graph is drawn at its real width so the text keeps its size).
  function graph(steps, minp, piS, W) {
    W = W || 360;
    var H = W > 500 ? 200 : 170, L = 30, R = 8, T = 10, B = 24;
    var total = piS, i;
    for (i = 0; i < steps.length; i++) total += steps[i].s;
    var tEnd = total + HOLD_S;
    var x = function (t) { return L + (W - L - R) * t / tEnd; };
    var y = function (v) { return T + (H - T - B) * (1 - v / 100); };
    var out = [];
    out.push('<svg viewBox="0 0 ' + W + " " + H + '" role="img" aria-label="Pump power over time">');
    // axes + grid
    [0, 25, 50, 75, 100].forEach(function (v) {
      out.push('<line x1="' + L + '" x2="' + (W - R) + '" y1="' + y(v) + '" y2="' + y(v) + '" stroke="var(--line)" stroke-width="1"/>');
      out.push('<text x="' + (L - 4) + '" y="' + (y(v) + 3) + '" text-anchor="end">' + v + "</text>");
    });
    var step = tEnd > 60 ? 20 : tEnd > 30 ? 10 : 5;
    for (var t = 0; t <= tEnd; t += step)
      out.push('<text x="' + x(t) + '" y="' + (H - 8) + '" text-anchor="middle">' + t + "s</text>");
    // machine pre-infusion band
    if (piS > 0) {
      out.push('<rect x="' + x(0) + '" y="' + T + '" width="' + (x(piS) - x(0)) + '" height="' + (H - T - B) + '" fill="var(--pi)"/>');
      out.push('<text x="' + ((x(0) + x(piS)) / 2) + '" y="' + (T + 12) + '" text-anchor="middle">PI</text>');
    }
    // hold tail band
    out.push('<rect x="' + x(total) + '" y="' + T + '" width="' + (x(tEnd) - x(total)) + '" height="' + (H - T - B) + '" fill="var(--hold)"/>');
    out.push('<text x="' + ((x(total) + x(tEnd)) / 2) + '" y="' + (T + 12) + '" text-anchor="middle">hold</text>');
    // power curve
    var pts = [], t0 = piS, items = [];
    for (i = 0; i < steps.length; i++) {
      var s = steps[i];
      // step name, and the trigger that ends the step before (where it would hand over to this one)
      items.push({ x: x(t0), name: s.n || "", why: i > 0 && steps[i - 1].u ? steps[i - 1].u : "" });
      pts.push(x(t0) + "," + y(raw(s.a, minp)));
      pts.push(x(t0 + s.s) + "," + y(raw(s.b, minp)));
      t0 += s.s;
    }
    var last = steps.length ? raw(steps[steps.length - 1].b, minp) : 100;
    out.push('<polyline points="' + pts.join(" ") + '" fill="none" stroke="var(--acc)" stroke-width="2" stroke-linejoin="round"/>');
    out.push('<line x1="' + x(total) + '" x2="' + x(tEnd) + '" y1="' + y(last) + '" y2="' + y(last) + '" stroke="var(--acc)" stroke-width="2" stroke-dasharray="4 4"/>');
    var labels = stepLabels(items, T, H - B, H + 2, 6.2, 14);
    out.push(labels.svg, "</svg>");
    if (items.length) out[0] = out[0].replace(" " + H + '"', " " + (labels.bottom + 4) + '"');
    return out.join("");
  }

  // The selected profile's graph and steps, shown under Profile recipe.
  function card(p, minp, piS, W) {
    if (!p) return "";
    if (p.kind === "manual")
      return '<div class="card"><p class="mut">Manual power</p></div>';
    var changed = p.edited || p.default_name !== undefined;
    var head = "<h3>" + esc(p.name) + (changed ? '<span class="pill ed">Edited</span>' +
      '<button class="restore" type="button">' + (isCustom(p) ? "Clear slot" : "Restore original") + "</button>" : "") + "</h3>";
    if (!p.steps.length)
      return '<div class="card">' + head + '<p class="mut">Empty · full power</p></div>';
    var trig = p.steps.some(function (s) { return s.u; });
    var rows = p.steps.map(function (s) {
      var pw = s.a === 0 && s.b === 0 ? "pause" : s.a === s.b ? fmt(s.a, 0) : fmt(s.a, 0) + "→" + fmt(s.b, 0);
      return "<tr><td>" + esc(s.n) + '</td><td class="n">' + (s.s > 0 ? fmt(s.s, 1) + " s" : "hold") + '</td><td class="n">' + pw + "</td>" +
        (trig ? "<td>" + (s.u ? "<code>" + esc(s.u) + '</code> <span class="mut">≤' + fmt(s.m, 0) + " s</span>" : "") + "</td>" : "") + "</tr>";
    });
    return '<div class="card">' + head + graph(p.steps, minp, piS, W) +
      '<table><tr><th>Step</th><th class="n">Time</th><th class="n">Power</th>' + (trig ? "<th>Until</th>" : "") + "</tr>" +
      rows.join("") + "</table></div>";
  }

  // POST the URLs one after the other (the device has few sockets).
  function posts(urls) {
    return urls.reduce(function (pr, u) {
      return pr.then(function () { return fetch(u, { method: "POST" }).catch(function () {}); })
        .then(function () { return new Promise(function (res) { setTimeout(res, 250); }); });
    }, Promise.resolve());
  }

  // Import a Decent or GaggiMate profile into a slot (Recipe syntax box).
  var lastProfiles = [], imp = { json: null, res: null };
  function importHtml() {
    return '<div class="imp"><h4>Import a profile</h4>' +
      '<p class="mut">A Decent (.json or .tcl) or GaggiMate (.json) profile</p>' +
      '<input type="file" accept=".json,.tcl,application/json,text/plain"> ' +
      '<label class="mut"><input type="checkbox" class="skip" checked> Leave out its pre-infusion steps</label>' +
      '<p class="mut">Full power = <input type="number" class="fb" min="1" max="20" step="0.5" value="9"> bar or ' +
      '<input type="number" class="ff" min="0.5" max="10" step="0.1" value="2"> ml/s</p>' +
      '<div class="res"></div></div>';
  }
  // Imports go to the Custom slots only: empty ones first in mind, used ones replaced.
  function slotOptions() {
    var o = "", pick = -1, first = -1;
    lastProfiles.forEach(function (p, i) {
      var slot = p.default_name || p.name;
      if (p.kind === "manual" || !/^Custom \d+$/.test(slot)) return;
      if (first < 0) first = i;
      if (pick < 0 && !p.steps.length) pick = i;
      var label = slot + (p.name !== slot ? " · " + p.name : "") + (p.steps.length ? "" : " (empty)");
      o += '<option value="' + i + '">' + esc(label) + "</option>";
    });
    return { html: o, pick: pick >= 0 ? pick : first };
  }
  function showImport(root) {
    var res = root.querySelector(".imp .res");
    if (!imp.json) { res.innerHTML = ""; return; }
    var q = function (c) { return root.querySelector(".imp " + c); };
    var r = EVFConvert(imp.json, { skipPreinfusion: q(".skip").checked,
                                   fullBar: parseFloat(q(".fb").value), fullFlow: parseFloat(q(".ff").value) });
    imp.res = r;
    if (r.error) { res.innerHTML = '<p class="err">' + esc(r.error) + "</p>"; return; }
    var so = slotOptions();
    res.innerHTML = '<p><b>Name</b> <input class="nm" maxlength="32" value="' + esc(r.name) + '"></p>' +
      '<textarea class="bp-recipe rc" maxlength="255">' + esc(r.recipe) + "</textarea>" +
      '<ul class="notes">' + r.notes.map(function (n) { return "<li>" + esc(n) + "</li>"; }).join("") + "</ul>" +
      '<p>Save to <select class="slot">' + so.html + '</select> <button type="button" class="save">Save and select</button> ' +
      '<span class="msg mut"></span></p>';
    var slotSel = res.querySelector(".slot"), msg = res.querySelector(".msg");
    if (so.pick >= 0) slotSel.value = String(so.pick);
    var warn = function () {
      var p = lastProfiles[parseInt(slotSel.value, 10)];
      msg.textContent = p && p.steps.length ? "Replaces " + p.name : "";
    };
    slotSel.onchange = warn;
    warn();
    res.querySelector(".save").onclick = function () {
      var btn = this, i = parseInt(res.querySelector(".slot").value, 10), p = lastProfiles[i];
      var name = res.querySelector(".nm").value.trim() || r.name, base = name, k = 2;
      var taken = function (n) {
        return lastProfiles.some(function (q, j) { return j !== i && q.name.toLowerCase() === n.toLowerCase(); });
      };
      while (taken(name)) name = (base.slice(0, 29) + " " + k++);
      btn.disabled = true;
      res.querySelector(".msg").textContent = "Saving…";
      posts(["/select/Shot%20profile/set?option=" + encodeURIComponent(p.name),
             "/text/Profile%20name/set?value=" + encodeURIComponent(name),
             "/text/Profile%20recipe/set?value=" + encodeURIComponent(res.querySelector(".rc").value.replace(/\s*\n\s*/g, " ").trim())])
        .then(function () { res.querySelector(".msg").textContent = "Saved"; setTimeout(render, 600); });
    };
  }
  function wireImport(root) {
    var box = root.querySelector(".imp");
    if (!box || box.wired) return;
    box.wired = true;
    box.querySelector('input[type="file"]').onchange = function () {
      var f = this.files && this.files[0];
      if (!f) return;
      f.text().then(function (t) { imp.json = t; showImport(root); });
    };
    box.querySelector(".skip").onchange = function () { showImport(root); };
    box.querySelector(".fb").oninput = box.querySelector(".ff").oninput = function () { showImport(root); };
  }

  // Profile cards: every profile in use as a tappable card under "Shot profile"; the selected one stands out.
  var PICK_ID = "bp-pick", pickNode = null, pickWant = "";
  function pickEl() {
    if (!pickNode) {
      pickNode = document.createElement("div");
      pickNode.id = PICK_ID;
      pickNode.className = BOX;
    }
    return pickNode;
  }
  function spark(steps) {  // tiny power curve, no axes
    var tot = 0, i;
    for (i = 0; i < steps.length; i++) tot += steps[i].s;
    var end = tot > 0 ? tot * 1.25 : 10, x = function (t) { return (100 * t / end).toFixed(1); };
    var y = function (v) { return (28 - 26 * Math.min(v, 100) / 100).toFixed(1); };
    var pts = [], t0 = 0;
    for (i = 0; i < steps.length; i++) {
      pts.push(x(t0) + "," + y(steps[i].a));
      t0 += steps[i].s;
      pts.push(x(t0) + "," + y(steps[i].b));
    }
    pts.push("100," + y(steps.length ? steps[steps.length - 1].b : 100));
    if (!steps.length) pts.unshift("0," + y(100));
    return '<svg viewBox="0 0 100 30" preserveAspectRatio="none" aria-hidden="true"><polyline points="' + pts.join(" ") +
      '" fill="none" stroke="currentColor" stroke-width="1.6" vector-effect="non-scaling-stroke" stroke-linejoin="round"/></svg>';
  }
  function isCustom(p) { return p.kind === "profile" && /^Custom \d+$/.test(p.default_name || p.name); }
  function inUse(p) { return p.edited || p.default_name !== undefined; }  // a Custom slot you filled in or renamed
  function drawPick() {
    if (!lastProfiles.length) return;
    var cur = pickWant || ACTIVE, blank = null, onBlank = null;
    function btn(name, label, sub, extra, on) {
      return '<button type="button" class="pick' + (on ? " on" : "") + (on && pickWant ? " wait" : "") + '" data-n="' + esc(name) + '"' +
        ' aria-pressed="' + on + '"><span class="pn">' + esc(label) + '</span><span class="pr">' +
        esc(sub) + "</span>" + extra + "</button>";
    }
    var cards = lastProfiles.map(function (p) {
      if (isCustom(p) && !inUse(p)) {  // blank Custom slots stay out of the grid
        if (p.name === cur) onBlank = p;
        else if (!blank) blank = p;
        return "";
      }
      var on = p.name === cur, rec = p.kind === "manual" ? "Manual power slider" : (p.rec || "Full power");
      return { manual: p.kind === "manual", html: btn(p.name, p.name, rec, p.kind === "manual" ? "" : spark(p.steps), on) };
    }).filter(function (c) { return c; });
    // "+ New custom": picks a blank slot to type a recipe into; it shows up as a card once saved.
    var nb = onBlank ? btn(onBlank.name, onBlank.name, "Blank: type a recipe in Profile recipe", "", true) :
      blank ? btn(blank.name, "+ New custom", blank.name + " is blank", "", false) : "";
    var html = '<div class="picks">' + cards.map(function (c) { return c.manual ? nb + c.html : c.html; }).join("") +
      (cards.some(function (c) { return c.manual; }) ? "" : nb) + "</div>";
    var el = pickEl();
    shotRows();
    if (el.innerHTML === html) return;
    el.innerHTML = html;
    var bs = el.querySelectorAll("button.pick");
    for (var i = 0; i < bs.length; i++) bs[i].onclick = function () {
      var n = this.getAttribute("data-n");
      if (n === ACTIVE && !pickWant) return;
      pickWant = n;  // shown at once; cleared when the device reports the change
      drawPick();
      posts(["/select/Shot%20profile/set?option=" + encodeURIComponent(n)]);
      clearTimeout(drawPick.t);
      drawPick.t = setTimeout(function () { pickWant = ""; drawPick(); }, 4000);
    };
  }
  // On this page the cards replace ESPHome's Shot profile dropdown (Home Assistant keeps it), and the
  // Manual power slider shows only while Manual is selected.
  function shotRows(root) {
    root = root || tableRoot();
    if (!root) return;
    var prow = pickRow(root);
    if (prow && pickEl().isConnected && prow.style.display !== "none") prow.style.display = "none";
    var man = lastProfiles.filter(function (p) { return p.kind === "manual"; })[0];
    var rows = root.querySelectorAll(".entity-row");
    for (var i = 0; i < rows.length; i++) {
      if (!rows[i].querySelector("esp-range-slider") || !/^\s*Manual power\b/.test(rows[i].textContent)) continue;
      var want = man && (pickWant || ACTIVE) === man.name ? "" : "none";
      if (rows[i].style.display !== want) rows[i].style.display = want;
    }
  }
  function pickRow(root) {  // the "Shot profile" row: the select that lists the profiles
    var sels = root.querySelectorAll("select");
    for (var i = 0; i < sels.length; i++)
      for (var k = 0; k < sels[i].options.length; k++)
        if (lastProfiles[0] && (sels[i].options[k].value === lastProfiles[0].name || sels[i].options[k].text === lastProfiles[0].name))
          return sels[i].closest(".entity-row");
    var rows = root.querySelectorAll(".entity-row");
    for (var r = 0; r < rows.length; r++)
      if (/^\s*Shot profile\b/.test(rows[r].textContent)) return rows[r];
    return null;
  }

  var SEL_ID = "bp-sel", selNode = null, selArgs = null, selW = 360;
  // Draw the selected profile's card, with the graph as wide as the column.
  function drawSel() {
    if (!selArgs) return;
    var sel = selEl();
    for (var k = 0; k < 2; k++) {
      var html = card(selArgs[0], selArgs[1], selArgs[2], selW);
      if (sel.innerHTML !== html) sel.innerHTML = html;
      var c = sel.querySelector(".card"), w = c ? Math.floor(c.clientWidth - 26) : 0;
      if (w < 200 || Math.abs(w - selW) < 4) break;
      selW = w;
    }
    var cur = selArgs[0], rb = sel.querySelector("button.restore");
    if (rb) rb.onclick = function () {  // back to the built-in recipe and name (a Custom slot: blank)
      if (isCustom(cur) && !rb.armed) {  // clearing deletes the recipe: ask for a second tap
        rb.armed = true;
        rb.textContent = "Tap again to clear";
        setTimeout(function () { if (rb.isConnected) { rb.armed = false; rb.textContent = "Clear slot"; } }, 4000);
        return;
      }
      rb.disabled = true;
      var steps = [];
      if (cur["default"] !== undefined) steps.push("/text/Profile%20recipe/set?value=" + encodeURIComponent(cur["default"]));
      if (cur.default_name !== undefined) steps.push("/text/Profile%20name/set?value=");
      posts(steps).then(function () { setTimeout(render, 500); });
    };
  }
  window.addEventListener("resize", function () {
    clearTimeout(drawSel.t);
    drawSel.t = setTimeout(drawSel, 200);
  });
  function selEl() {
    if (!selNode) {
      selNode = document.createElement("div");
      selNode.id = SEL_ID;
      selNode.className = BOX;
    }
    return selNode;
  }

  // Shot history: the newest page is refreshed with the page; older pages load on "Show more".
  var older = [], lastShots = null;
  function mergedShots(data) {
    var seen = {}, all = [];
    data.shots.concat(older).forEach(function (s) { if (!seen[s.n]) { seen[s.n] = 1; all.push(s); } });
    all.sort(function (a, b) { return b.n - a.n; });
    return all.slice(0, data.count);
  }
  function shotsBox(data) {
    var list = mergedShots(data);
    var fmtT = function (t) {
      if (!t) return "—";
      var d = new Date(t * 1000);
      return d.toLocaleDateString(undefined, { month: "short", day: "numeric" }) + " " +
        d.toLocaleTimeString(undefined, { hour: "2-digit", minute: "2-digit" });
    };
    var na = '<span class="mut">—</span>';
    // Columns only a pump dimmer fills in are left out when no shot has them.
    var some = function (k) { return !list.length || list.some(function (s) { return s[k] !== null && s[k] !== ""; }); };
    var pi = some("pi"), stg = some("st"), cols = 5 + (pi ? 2 : 0) + (stg ? 1 : 0);
    var g = function (v) { return v === null || v === undefined ? na : fmt(v, 1) + " g"; };
    var stages = function (st) {
      if (!st) return na;
      return st.split("|").map(function (x) {
        var i = x.lastIndexOf(":");
        return i < 0 ? esc(x) : esc(x.slice(0, i)) + ": " + esc(x.slice(i + 1)) + "g";
      }).join("<br>");
    };
    var rows = list.map(function (s) {
      var open = !!openTraces[s.n];
      var td = function (label, v, cls) { return '<td data-l="' + label + '"' + (cls ? ' class="' + cls + '"' : "") + ">" + v + "</td>"; };
      return '<tr class="row' + (open ? " sel" : "") + '" data-n="' + s.n + '" title="Show this shot\'s graph">' +
        td("#", (open ? "▾ " : "▸ ") + s.n, "n") + td("When", fmtT(s.t)) + td("Profile", esc(s.p)) +
        td("Time", fmt(s.d, 1) + " s", "n") +
        (pi ? td("PI", s.pi === null ? na : fmt(s.pi, 1) + " s", "n") + td("At PI end", g(s.gh), "n") : "") +
        td("Yield", g(s.g), "n") + (stg ? td("Stages", stages(s.st), "stg wide") : "") + "</tr>" +
        (open ? '<tr class="trace"><td colspan="' + cols + '"><div class="tbox">' + traceHtml(s) + "</div></td></tr>" : "");
    });
    var th = function (label, tip, n) { return "<th" + (n ? ' class="n"' : "") + ' title="' + tip + '">' + label + "</th>"; };
    return '<details class="shots"' + (shotsOpen ? " open" : "") + '><summary>Shot history<span class="meta">' +
      list.length + " of " + data.count + (data.total > data.count ? " · " + data.total + " total" : "") + "</span></summary>" +
      (rows.length ? '<div class="hist"><table><tr>' + th("#", "Shot number", 1) + th("When", "Start of the shot") +
        th("Profile", "Profile, or mode and target temperature") +
        th("Time", "Length of the shot", 1) +
        (pi ? th("PI", "Machine's own pre-infusion before the handover", 1) + th("At PI end", "Cup weight at the handover", 1) : "") +
        th("Yield", "Cup weight once the drips stop", 1) +
        (stg ? th("Stages", "Grams added in each stage, up to the last pump stroke") : "") +
        "</tr>" + rows.join("") + "</table></div>" : '<p class="mut">No shots yet.</p>') +
      '<div class="foot"><span></span><span>' +
      (list.length < data.count ? '<button type="button" id="bp-more">Show more</button> ' : "") +
      '<button type="button" id="bp-clear">Clear history</button></span></div></details>';
  }
  var shotsOpen = true;

  // One shot's graph, loaded from /shot_trace.json when its row is clicked.
  var openTraces = {}, traces = {};  // several shots' graphs can be open at once
  function traceHtml(s) {
    var t = traces[s.n];
    if (!t || t === "loading") return '<div class="note">Loading the graph…</div>';
    if (t === "error") return '<div class="note">Couldn\'t load the graph.</div>';
    if (t.none) return '<div class="note">No graph available.</div>';
    // With a boiler probe the graph starts before the shot (`lead` samples) and goes on after it.
    var lead = t.lead || 0, d = { key: "shot" + s.n, marks: t.marks || [], t0: -lead * t.dt, end: s.d };
    var last = -lead * t.dt, end = t.lead === undefined ? s.d + 1 : Infinity;
    KEYS.forEach(function (k) {
      d[k] = [];
      (t[k] || []).forEach(function (v, i) {
        var at = (i - lead) * t.dt;
        if (at > end) return;
        d[k].push([at, v]);
        last = Math.max(last, at);
      });
    });
    if (t.target !== undefined) d.target = [[d.t0, t.target], [last, t.target]];
    d.marks = d.marks.filter(function (m) { return m[0] <= end; });
    d.why = trigLabels(s.tr, d.marks);
    return chartSvg(d, last) +
      '<div class="legend">' + KEYS.filter(function (k) { return lastVal(d[k]) !== null; }).map(function (k) {
        return legendItem(COLORS[k], NAMES[k] + " (" + UNITS[k] + ")");
      }).join("") + "</div>" +
      '<div class="note">Shot #' + s.n + " · " + esc(s.p) + " · " + fmt(s.d, 1) + " s" +
      (t.target === undefined ? "" : " · target " + fmt(t.target, 1) + " °C") +
      (t.offset === undefined ? "" : " · offset " + fmt(t.offset, 1) + " °C") +
      (t.shot_heating === undefined ? "" : " · shot heating " + fmt(t.shot_heating, 0) + " %") +
      (t.more ? " · still recording the recovery" : "") + "</div>";
  }
  // What ended each step, from the shot's trigger notes ("Soak +2.0g 6.1s, Peak max 8s, Hold skipped 5.4g"):
  // a label for the mark where the next step starts, keyed by mark index.
  function trigLabels(tr, marks) {
    var out = {}, from = 0;
    (tr || "").split(", ").forEach(function (note) {
      var m = /^(.+) (skipped [\d.]+g|max [\d.]+s|\+?[\d.]+g(?:\/s)? [\d.]+s)$/.exec(note);
      if (!m) return;
      for (var i = from; i < marks.length - 1; i++) {
        if (marks[i][1] !== m[1]) continue;
        out[i + 1] = /^skipped/.test(m[2]) ? "skipped" : /^max/.test(m[2]) ? m[2] : m[2].replace(/ [\d.]+s$/, "");
        from = i + 1;
        return;
      }
    });
    return out;
  }
  function toggleTrace(n) {
    if (openTraces[n]) delete openTraces[n];
    else openTraces[n] = true;
    if (openTraces[n] && (!traces[n] || traces[n] === "error")) {
      traces[n] = "loading";
      loadTrace(n);
    }
    drawShots();
  }
  function loadTrace(n) {
    getJSON("/shot_trace.json?n=" + n).then(function (t) {
      traces[n] = t;
      if (t.more) setTimeout(function () { loadTrace(n); }, 10000);
    }).catch(function () { traces[n] = "error"; }).then(drawShots);
  }
  function explain(minp, mode, piS) {
    var ho = mode === "Off" ? "from the button press" : mode === "Fixed time" ? fmt(piS, 1) + " s after the button press" :
      "after the machine's pre-infusion (≈" + fmt(piS, 1) + " s)";
    return '<dl class="ref">' +
      "<dt>Format</dt><dd><code>name time power [until trigger] [max time]; …</code> · the last step may leave out its time</dd>" +
      "<dt>Power</dt><dd>% of full pump power · <code>0</code> pause" + (minp > 0 ? " · never below " + fmt(minp, 0) + " (minimum)" : "") + " · <code>25-100</code> ramp, then hold</dd>" +
      "<dt>Until</dt><dd><code>3g</code> cup weight · <code>+4g</code> gained in step · <code>1.5g/s</code> / <code>&lt;1g/s</code> flow · <code>max 20s</code> limit</dd>" +
      "<dt>Timing</dt><dd>Starts " + ho + ". The last step holds until the shot stops. Without a scale, steps run their time.</dd>" +
      "<dt>Edit</dt><dd>Tap a profile's card, then edit <i>Profile recipe</i> in the Profile section.</dd>" +
      "</dl>";
  }

  // Put the history box right after ESPHome's "Shot" section (inside its shadow DOM).
  function tableRoot() {
    var app = document.querySelector("esp-app");
    var t = app && app.shadowRoot && app.shadowRoot.querySelector("esp-entity-table");
    return t && t.shadowRoot;
  }
  var shotsNode = null;
  function shotsEl() {
    if (!shotsNode) {
      shotsNode = document.createElement("section");
      shotsNode.id = SHOTS_ID;
      shotsNode.className = BOX;
      hoverOn(shotsNode);
    }
    return shotsNode;
  }
  // "Profile recipe": the page draws a one-line input. Hide it and edit in a tall text box instead;
  // a change is handed back to the input, so the page saves it as usual. Enter saves.
  var RECIPE = "text/Profile recipe", recipeTa = null;
  function recipeBox(root) {
    var inp = root.querySelector('input[name="' + RECIPE + '"]');
    if (!inp) return;
    if (inp.style.display !== "none" || !recipeTa || !recipeTa.isConnected) {
      if (recipeTa) recipeTa.remove();
      var ta = document.createElement("textarea");
      ta.className = "bp-recipe";
      ta.spellcheck = false;
      ta.maxLength = inp.maxLength > 0 ? inp.maxLength : 255;
      ta.value = inp.value;
      ta.addEventListener("keydown", function (e) { if (e.key === "Enter" && !e.shiftKey) { e.preventDefault(); ta.blur(); } });
      ta.addEventListener("change", function () {
        inp.value = ta.value.replace(/\s*\n\s*/g, " ").trim();
        inp.dispatchEvent(new Event("change", { bubbles: true }));
      });
      inp.style.display = "none";
      inp.after(ta);
      var row = inp.closest(".entity-row");
      if (row) row.classList.add("bp-wide-row");
      recipeTa = ta;
      recipeTa.inp = inp;
    }
  }
  setInterval(function () {  // follow the device's value (profile switched, reset) unless editing
    if (recipeTa && recipeTa.isConnected && document.activeElement !== recipeTa &&
        !(recipeTa.getRootNode().activeElement === recipeTa) && recipeTa.value !== recipeTa.inp.value)
      recipeTa.value = recipeTa.inp.value;
  }, 1000);

  // Page layout: one centred column instead of entities beside a half-screen log, with the Shot
  // profiles box moved into that column so the debug log comes last.
  var LAYOUT = "h1+div:not(#bp-sub){display:none}" +  // "started ... ago" (shown as the Uptime entity instead)
    ".flex-grid-half{display:block!important;max-width:900px;margin:0 auto}" +
    ".flex-grid-half .col{width:auto!important;display:block!important;overflow:visible!important;margin:8px!important}" +
    "#" + ID + "{margin:16px 0 8px;padding:0;max-width:none}" +
    "@media (max-width:700px){form.tab-container{display:flex;flex-wrap:wrap;gap:6px;align-items:center}" +
    "form.tab-container input[type=file]{min-width:0;max-width:100%}}";
  var appObserved = false;
  function layout() {
    var app = document.querySelector("esp-app"), ar = app && app.shadowRoot;
    if (!ar) return;
    if (!ar.getElementById("bp-layout")) {
      var st = document.createElement("style");
      st.id = "bp-layout";
      st.textContent = cssText() + LAYOUT;
      ar.appendChild(st);
    }
    // Page title: "<project> · <machine>".
    var h1 = ar.querySelector("h1");
    var named = h1 && h1.textContent.trim().match(/^EspressoVibeFlow ([^·].*)$/);
    if (named && MACHINE === "Machine") MACHINE = named[1];
    if (h1 && MACHINE !== "Machine") {
      var title = PROJECT + " · " + MACHINE;
      if (h1.textContent.trim() !== title) {
        // Change the text node, not the element, so ESPHome's page code still owns it.
        var tw = document.createTreeWalker(h1, NodeFilter.SHOW_TEXT), tn;
        while ((tn = tw.nextNode()) && !tn.data.trim());
        if (tn) tn.data = title; else h1.textContent = title;
      }
      if (document.title !== title) document.title = title;
    }
    // Subheading: the active profile and its recommendation (or the heater status), in place of ESPHome's hidden "started ... ago" line.
    if (h1 && (ACTIVE || HEATER)) {
      var sub = ar.getElementById("bp-sub");
      if (!sub) {
        sub = document.createElement("div");
        sub.id = "bp-sub";
        sub.style.cssText = "text-align:center;opacity:.75;font-size:.95em;margin:2px 0 6px";
      }
      var anchor = h1.nextElementSibling && h1.nextElementSibling.id !== "bp-sub" ? h1.nextElementSibling : h1;
      if (anchor.nextElementSibling !== sub) anchor.after(sub);
      var txt = !ACTIVE ? HEATER : ACTIVE + (FLUSH ? " (flush, then " + FLUSH + ")" : "") + (REC ? " - " + REC : "");
      if (sub.textContent !== txt) sub.textContent = txt;
    }
    var table = ar.querySelector("esp-entity-table"), box = document.getElementById(ID) || ar.getElementById(ID);
    if (table && box && table.nextElementSibling !== box) table.after(box);
    if (!appObserved) {
      appObserved = true;
      new MutationObserver(function () { layout(); }).observe(ar, { childList: true, subtree: true });
    }
  }

  var observed = false;
  function place() {
    layout();
    var el = shotsEl(), root = tableRoot();
    if (root) {
      if (!root.getElementById("bp-style")) {
        var st = document.createElement("style");
        st.id = "bp-style";
        st.textContent = cssText();
        root.appendChild(st);
      }
      recipeBox(root);
      // On a phone, the recipe box and sliders get a line of their own instead of overflowing.
      var sl = root.querySelectorAll("esp-range-slider");
      for (var q = 0; q < sl.length; q++) {
        var srow = sl[q].closest(".entity-row");
        if (srow && !srow.classList.contains("bp-wide-row")) srow.classList.add("bp-wide-row");
      }
      var rin = root.querySelector('input[name="' + RECIPE + '"]'), rrow = rin && rin.closest(".entity-row");
      if (rrow && rrow.nextElementSibling !== selEl()) rrow.after(selEl());
      var prow = pickRow(root);
      if (prow && prow.nextElementSibling !== pickEl()) prow.after(pickEl());
      shotRows(root);
      var heads = root.querySelectorAll(".tab-header");
      if (heads.length && !observed) {
        observed = true;
        new MutationObserver(function () { place(); }).observe(root, { childList: true, subtree: true });
      }
      for (var i = 0; i < heads.length; i++) {
        if (heads[i].textContent.trim() !== HISTORY_AFTER) continue;
        var after = heads[i].nextElementSibling;  // the section's entity list
        var live = liveEl();
        if (HISTORY && heads[i].previousElementSibling !== live) heads[i].before(live);  // Live shot above Shot
        if (HISTORY && after && after.nextElementSibling !== el) after.after(el);
        return;
      }
    }
    if (!HISTORY) return;
    // Fallback: below the profiles box at the end of the page.
    if (!el.parentNode) {
      var app0 = document.querySelector("esp-app");
      var pb = document.getElementById(ID) || (app0 && app0.shadowRoot && app0.shadowRoot.getElementById(ID));
      if (pb) pb.after(el); else document.body.appendChild(el);
    }
    if (!liveEl().parentNode) document.body.prepend(liveEl());
  }

  var busy = false;
  // Settings the graph needs, kept from the page's event stream so a profile change costs one request.
  var SETTINGS = ["number/Minimum pump power", "select/Pre-infusion handover", "number/Handover time",
                  "sensor/Machine pre-infusion time"];
  var settings = {};
  function render(quick) {
    if (busy || !SHOTS) return;
    if (!PROFILES) return renderShots();
    busy = true;
    var r = [];
    var have = SETTINGS.every(function (k) { return k in settings; });
    var seq = [
      function () { return getJSON("/profiles.json"); },
      function () {
        HISTORY = !!r[0].history;
        return !HISTORY ? null : quick && lastShots ? Promise.resolve(lastShots) :
          getJSON("/shots.json?offset=0&limit=20").catch(function () { return { total: 0, count: 0, max: 100, shots: [] }; });
      },
    ].concat(SETTINGS.map(function (k) {
      return function () { return quick && have ? Promise.resolve(settings[k]) : entity(encodeURI(k)); };
    }));
    seq.reduce(function (p, f) {
      return p.then(f).then(function (v) { r.push(v); });
    }, Promise.resolve()).then(function () {
      var data = r[0], shots = r[1], minp = parseFloat(r[2]) || 0, mode = r[3] || "Auto-detect";
      if (data.machine) MACHINE = data.machine;
      var act = data.profiles[data.active];
      if (act) { ACTIVE = act.name; REC = act.rec || ""; }
      FLUSH = data.flush_to || "";
      var hoT = parseFloat(r[4]), measured = parseFloat(r[5]);
      var piS = mode === "Off" ? 0 : mode === "Fixed time" ? (hoT || 0) :
        (measured > 0 ? measured : (data.machine_pi || 0));
      selArgs = [data.profiles[data.active], minp, piS];
      drawSel();
      var app = document.querySelector("esp-app");
      var box = document.getElementById(ID) || (app && app.shadowRoot && app.shadowRoot.getElementById(ID));
      var openState = box && box.querySelector("details.main") ? box.querySelector("details.main").open : true;
      var sh = shotsEl();
      if (sh.querySelector("details.shots")) shotsOpen = sh.querySelector("details.shots").open;
      if (!box) {
        box = document.createElement("section");
        box.id = ID;
        box.className = BOX;
        document.body.appendChild(box);
      }
      if (!box.querySelector(".refh")) {
        box.innerHTML = '<details class="main"' + (openState ? " open" : "") + '><summary>Recipe syntax</summary>' +
          '<div class="refh"></div>' + importHtml() + "</details>";
      }
      var ref = explain(minp, mode, piS), refh = box.querySelector(".refh");
      if (refh.getAttribute("data-h") !== ref) { refh.innerHTML = ref; refh.setAttribute("data-h", ref); }
      wireImport(box);
      // A rename shows at once: the cards and subheading use these names, and ESPHome's own dropdown
      // (which keeps the names from page load) is hidden on this page.
      lastProfiles = data.profiles;
      drawPick();
      layout();
      lastShots = shots;
      if (HISTORY) drawShots();
      place();
    }).catch(function (e) {
      if (missing(".entity-row", /^\s*Shot profile\b/)) {  // no features/flow.yaml
        PROFILES = false;
        return entity(encodeURI("text_sensor/Heater status")).then(function (v) { if (v && !HEATER) HEATER = v; layout(); });
      }
      console.warn("profiles panel:", e);
    }).then(function () { busy = false; if (!PROFILES) renderShots(); });
  }
  // True once ESPHome has listed the entities and none matches: the feature isn't in this build. (The device
  // answers an unknown address with nothing at all, so a failed request doesn't tell.)
  function missing(sel, name) {
    var root = tableRoot();
    if (!root || !root.querySelector(".entity-row")) return false;
    return ![].some.call(root.querySelectorAll(sel), function (el) { return name.test(el.textContent); });
  }
  // Without profiles: just the history.
  function renderShots() {
    busy = true;
    getJSON("/shots.json?offset=0&limit=20", 1).then(function (d) {
      HISTORY = true;
      lastShots = d;
      drawShots();
      place();
    }).catch(function () { if (missing(".tab-header", /^\s*Shot\s*$/)) SHOTS = false; }).then(function () { busy = false; });
  }

  var soonT = 0;
  function soon() {  // re-read /profiles.json shortly after a change (coalesces bursts)
    clearTimeout(soonT);
    soonT = setTimeout(function () { if (busy) soon(); else render(true); }, 250);
  }

  function drawShots() {
    var sh = shotsEl();
    if (sh.querySelector("details.shots")) shotsOpen = sh.querySelector("details.shots").open;
    sh.innerHTML = shotsBox(lastShots);
    var btn = sh.querySelector("#bp-clear");
    if (btn) btn.onclick = function () {
      if (!confirm("Clear the whole shot history?")) return;
      older = [];
      fetch("/shots/clear", { method: "POST", headers: { "Content-Length": "0" } }).then(function () { render(); });
    };
    var rows = sh.querySelectorAll("tr.row");
    for (var i = 0; i < rows.length; i++)
      rows[i].onclick = function () { toggleTrace(parseInt(this.getAttribute("data-n"), 10)); };
    var more = sh.querySelector("#bp-more");
    if (more) more.onclick = function () {
      more.disabled = true;
      getJSON("/shots.json?offset=" + mergedShots(lastShots).length + "&limit=20").then(function (d) {
        older = older.concat(d.shots);
        drawShots();
      }).catch(function () { more.disabled = false; });
    };
  }

  // ---- Live shot chart ---------------------------------------------------------------
  // Samples come from ESPHome's state events. Each series is a list of [seconds since the
  // button press, value or null]. A new shot clears the chart; the last shot stays until then.
  var KEYS = ["power", "flow", "bar", "temp", "heat"];  // a series without any values is left out
  var COLORS = { power: "#2a6fdb", flow: "#12805c", bar: "#e07b00", temp: "#c43d6b", heat: "#7a5cc4" };
  var NAMES = { power: "Pump power", flow: "Flow", bar: "Est. pressure", temp: "Temperature", heat: "Heater power" };
  var UNITS = { power: "%", flow: "g/s", bar: "bar", temp: "°C", heat: "%" };
  var SRC = {
    "sensor/Pump power": "power", "sensor/Scale flow": "flow", "sensor/Estimated pressure": "bar",
    "sensor/Boiler temperature": "temp", "sensor/Heater power": "heat",
  };
  function newLive(running, phase) {
    return { running: running, t0: Date.now(), end: 0, st: null, power: [], flow: [], bar: [], temp: [], heat: [], marks: [], phase: phase, has: running };
  }
  var live = newLive(false, "");
  var liveNode = null, liveTimer = null;
  function liveEl() {
    if (!liveNode) {
      liveNode = document.createElement("section");
      liveNode.id = LIVE_ID;
      liveNode.className = BOX;
      liveNode.innerHTML = '<details class="live" open><summary>Live shot<span class="meta"></span></summary><div class="body"></div></details>';
      hoverOn(liveNode);
    }
    return liveNode;
  }
  function nowS() { return (Date.now() - live.t0) / 1000; }
  function num(v) { return typeof v === "number" && isFinite(v) ? v : null; }
  function onState(e) {
    var j;
    try { j = JSON.parse(e.data); } catch (x) { return; }
    var id = j.id || j.name_id;
    if (SETTINGS.indexOf(id) >= 0 && "value" in j) settings[id] = j.value;
    if (id === "select/Shot profile" && j.value) {
      ACTIVE = j.value;
      if (pickWant === j.value) pickWant = "";
      drawPick();
      layout();
    }
    if (id === "text_sensor/Heater status" && typeof j.value === "string") {
      if (HEATER !== j.value) setTimeout(loadBoiler, 1500);  // the target may have changed
      HEATER = j.value;
      layout();
    }
    if (SRC[id] === "temp" || SRC[id] === "heat") boilerSample(SRC[id], num(j.value));
    if (id === "text_sensor/Recommendation" && typeof j.value === "string") { REC = j.value; layout(); }
    if (id === "select/Shot profile" || id === "text/Profile recipe" || id === "text/Profile name" || id === "number/Minimum pump power" ||
        id === "select/Pre-infusion handover" || id === "number/Handover time") soon();
    if (id === "binary_sensor/Shot running") {
      if (j.value === true && !live.running) {
        live = newLive(true, live.phase);
        if (live.phase && live.phase !== "Idle") live.marks.push([0, live.phase]);
      } else if (j.value === false && live.running) {
        live.running = false;
        live.end = live.st !== null ? live.st : nowS();  // the end is only noticed a little later
        KEYS.forEach(function (k) { live[k] = live[k].filter(function (p) { return p[0] <= live.end + 3; }); });
      }
    } else if (id === "sensor/Shot time") {
      // Page opened mid-shot: line the chart up with the shot timer once.
      var st = num(j.value);
      if (st !== null && live.running) live.st = st;
      if (st !== null && live.running && !live.synced) {
        live.synced = true;
        var shift = st - nowS();
        if (shift > 0.5) {
          live.t0 -= shift * 1000;
          KEYS.forEach(function (k) { live[k].forEach(function (p) { p[0] += shift; }); });
          live.marks.forEach(function (m) { m[0] += shift; });
          backfill();
        }
      }
      return;
    } else if (id === "text_sensor/Shot phase") {
      var ph = typeof j.value === "string" ? j.value : j.state;
      if (ph && ph !== live.phase) {
        live.phase = ph;
        if (live.running && ph !== "Idle") live.marks.push([nowS(), ph]);
      }
    } else if (SRC[id]) {
      if (!live.running && !(live.end && nowS() < live.end + 3)) return;  // keep 3 s after the end
      live[SRC[id]].push([nowS(), num(j.value)]);
    } else {
      return;
    }
    scheduleLive();
  }
  // Page opened mid-shot: fill in the shot so far from the device's trace (recorded from the button press).
  function backfill() {
    var run = live;
    getJSON("/shot_trace.json?n=live").then(function (t) {
      if (!t || t.none || live !== run || !run.running) return;
      KEYS.forEach(function (k) {
        var cut = run[k].length ? run[k][0][0] : nowS(), before = [];
        (t[k] || []).forEach(function (v, i) {
          var at = (i - (t.lead || 0)) * t.dt;
          if (at >= 0 && at < cut) before.push([at, num(v)]);
        });
        run[k] = before.concat(run[k]);
      });
      var marks = (t.marks || []).filter(function (m) { return m[0] < nowS(); }), last = marks[marks.length - 1];
      run.marks = marks.concat(run.marks.filter(function (m) { return !last || (m[0] > last[0] && m[1] !== last[1]); }));
      scheduleLive();
    }).catch(function () {});
  }
  // ---- The boiler's last 10 minutes, always shown ------------------------------------------
  // Loaded from the device's memory (/boiler.bin, see components/boiler_log/boiler_ring.h) when the page opens
  // and now and then, and kept up to date from the state events in between. Times are Date.now().
  var BOILER_S = 600;
  var boiler = null;  // {temp, heat, target: [[ms, value or null]]}, null = no probe or not loaded yet
  function loadBoiler() {
    if (document.hidden) return;
    fetch("/boiler.bin").then(function (r) { if (!r.ok) throw 0; return r.arrayBuffer(); }).then(function (buf) {
      boiler = readBoiler(new DataView(buf), Date.now());
      scheduleLive();
    }).catch(function () {});
  }
  function readBoiler(v, now) {
    var size = v.getUint16(0, true), head = v.getUint16(2, true), count = v.getUint16(4, true);
    var out = { temp: [], target: [], heat: [] };
    for (var ago = count - 1; ago >= 0; ago--) {
      var i = (head + size - 1 - ago) % size, at = now - ago * 1000;
      var t = v.getUint16(8 + 2 * i, true), g = v.getUint16(8 + 2 * (size + i), true), h = v.getUint8(8 + 4 * size + i);
      out.temp.push([at, t === 0xFFFF ? null : t / 10]);
      out.target.push([at, g === 0xFFFF ? null : g / 10]);
      out.heat.push([at, h === 0xFF ? null : h]);
    }
    return out;
  }
  function boilerSample(k, v) {
    if (!boiler) { if (k === "temp" && !boilerSample.asked) { boilerSample.asked = true; loadBoiler(); setInterval(loadBoiler, 20000); } return; }
    var now = Date.now();
    boiler[k].push([now, v]);
    if (boiler[k][0][0] < now - BOILER_S * 1000) boiler[k].shift();
    if (!document.hidden) scheduleLive();
  }
  function boilerHtml() {
    if (!boiler || lastVal(boiler.temp) === null) return "";
    var now = Date.now(), d = { key: "boiler", t0: -BOILER_S, minutes: true, th: 120, marks: [], power: [], flow: [], bar: [] };
    ["temp", "heat", "target"].forEach(function (k) {
      d[k] = boiler[k].map(function (p) { return [(p[0] - now) / 1000, p[1]]; }).filter(function (p) { return p[0] >= -BOILER_S; });
    });
    var goal = d.target.length ? d.target[d.target.length - 1][1] : null, heat = lastVal(d.heat);
    return '<div class="note"><b>Boiler, last 10 minutes</b></div>' + chartSvg(d, 0) + '<div class="legend">' +
      legendItem(COLORS.temp, NAMES.temp, fmt(lastVal(d.temp), 1) + " °C") +
      (goal === null ? "" : legendItem("var(--mut)", "Target", fmt(goal, 1) + " °C")) +
      (heat === null ? "" : legendItem(COLORS.heat, NAMES.heat, fmt(heat, 0) + " %")) + "</div>";
  }

  // ---- Values under the pointer, on every chart --------------------------------------------
  var charts = {}, hover = null;  // by key: what chartSvg drew and its time axis
  function hoverOn(node) {
    function at(e) {
      var svg = e.target.closest && e.target.closest("svg[data-key]");
      if (!svg) return leave();
      var box = svg.getBoundingClientRect();
      if (hover && hover.key !== svg.getAttribute("data-key")) leave();
      hover = hover || { key: svg.getAttribute("data-key"), node: node };
      hover.px = (e.clientX - box.left) * 640 / box.width;
      drawHover();
    }
    function leave() {
      var g = hover && hover.node.querySelector('svg[data-key="' + hover.key + '"] .hov');
      if (g) g.innerHTML = "";
      if (g && hover.legend) hover.box.innerHTML = hover.legend;
      hover = null;
    }
    node.addEventListener("pointermove", at);
    node.addEventListener("pointerdown", at);
    node.addEventListener("pointerleave", leave);
  }
  function drawHover() {
    var c = hover && charts[hover.key], g = c && hover.node.querySelector('svg[data-key="' + hover.key + '"] .hov');
    if (!g) return;
    var px = Math.max(c.left, Math.min(hover.px, c.right)), t = c.a + (px - c.left) * (c.b - c.a) / (c.right - c.left);
    var parts = [c.d.minutes ? fmt(-t / 60, 1) + " min ago" : fmt(t, 1) + " s"];
    ["temp", "target", "heat", "power", "flow", "bar"].forEach(function (k) {
      var best = null;
      (c.d[k] || []).forEach(function (p) { if (!best || Math.abs(p[0] - t) < Math.abs(best[0] - t)) best = p; });
      if (!best || best[1] === null || (k !== "target" && Math.abs(best[0] - t) > 5)) return;
      var name = { target: "target ", heat: "heater ", power: "pump ", bar: "~" }[k] || "";
      parts.push(name + fmt(best[1], k === "heat" || k === "power" ? 0 : 1) + " " + (UNITS[k] || "°C"));
    });
    g.innerHTML = '<line x1="' + px + '" x2="' + px + '" y1="' + c.top + '" y2="' + c.bottom + '" style="stroke:var(--mut)"/>';
    var svg = g.parentNode, text = parts.join(" · ");
    if (svg.getBoundingClientRect().width > 500) {
      g.innerHTML += '<text x="' + (c.left + 4) + '" y="9">' + text + "</text>";
      return;
    }
    // On a phone the chart's own text is too small: the values take the legend's place.
    var box = svg.nextElementSibling;
    if (hover.box !== box) { hover.box = box; hover.legend = box.innerHTML; }
    box.textContent = text;
  }
  function scheduleLive() {
    if (liveTimer) return;
    liveTimer = setTimeout(function () { liveTimer = null; drawLive(); }, 300);
  }
  function lastVal(s) {
    for (var i = s.length - 1; i >= 0; i--) if (s[i][1] !== null) return s[i][1];
    return null;
  }
  function liveSvg() {
    live.key = "live";
    return chartSvg(live, live.running ? nowS() : (live.end ? live.end + 3 : nowS()));
  }
  // d: {power, flow, bar, temp: [[s, value or null]], marks: [[s, phase name]]}. tNow: where held lines end.
  // Temperature and heater power get panels of their own under the others, on the same time axis. Optional:
  // key (for the values under the pointer), t0 (start of the axis, < 0 = before the shot), minutes (the axis is
  // "minutes ago"), th (height of the temperature panel), target (dashed), end (of the shot).
  function chartSvg(d, tNow) {
    var has = {}, W = 640, L = 34, R = 62, T = 18, B = 22;
    KEYS.forEach(function (k) { has[k] = lastVal(d[k]) !== null; });
    var main = has.power || has.flow || has.bar || !has.temp, TH = d.th || 80, HH = 34;
    var bottom = main ? 208 : 0;                       // of the upper panel
    var T2 = bottom + 24, B2 = has.temp ? T2 + TH : bottom;  // the temperature panel
    var H1 = B2 + 14, H2 = has.heat ? H1 + HH : B2;          // the heater panel
    var H = H2 + B;
    var t0 = d.t0 || 0, tEnd = d.minutes ? 0 : Math.max(30, Math.ceil(tNow / 10) * 10);
    var x = function (t) { return L + (W - L - R) * (Math.max(t0, Math.min(t, tEnd)) - t0) / (tEnd - t0); };
    var yr = function (v, max) { return T + (bottom - T) * (1 - Math.max(0, Math.min(v, max)) / max); };
    var MAXB = 16, MAXF = 4;
    function axis(ax, ay, k, text, left) {
      if (has[k]) o += '<text x="' + ax + '" y="' + ay + '"' + (left ? ' text-anchor="end"' : "") + ' style="fill:' + COLORS[k] + '">' + text + "</text>";
    }
    var o = '<svg viewBox="0 0 ' + W + " " + H + '" role="img" aria-label="' + (d.minutes ? "Boiler temperature chart" : "Shot chart") + '"' +
      (d.key ? ' data-key="' + d.key + '"' : "") + ">";
    if (d.key) charts[d.key] = { d: d, a: t0, b: tEnd, left: L, right: W - R, top: main ? T : T2, bottom: H2 };
    // Machine pre-infusion: shaded until the first step after it.
    for (var i = 0; i < d.marks.length; i++) {
      if (d.marks[i][1] !== "Machine pre-infusion") continue;
      var nx = d.marks[i + 1] ? d.marks[i + 1][0] : tNow;
      o += '<rect x="' + x(d.marks[i][0]) + '" y="' + T + '" width="' + Math.max(0, x(nx) - x(d.marks[i][0])) +
        '" height="' + (H2 - T) + '" style="fill:var(--pi)"/>';
    }
    // Grid: 5 lines shared by the scales.
    for (var k = 0; main && k <= 4; k++) {
      var gy = T + (bottom - T) * k / 4;
      o += '<line x1="' + L + '" x2="' + (W - R) + '" y1="' + gy + '" y2="' + gy + '" style="stroke:var(--line)"/>';
      axis(L - 4, gy + 3, "power", 100 - 25 * k, true);
      axis(W - R + 4, gy + 3, "bar", MAXB - MAXB / 4 * k);
      axis(W - R + 30, gy + 3, "flow", MAXF - MAXF / 4 * k);
    }
    if (main) {
      axis(L - 4, T - 9, "power", "%", true);
      axis(W - R + 4, T - 9, "bar", "bar");
      axis(W - R + 30, T - 9, "flow", "g/s");
    }
    if (has.temp) {  // whole 5 degree steps around the readings, at least 10 degrees
      var temps = d.temp.concat(d.target || []).map(function (p) { return p[1]; }).filter(function (v) { return v !== null; });
      var hi = Math.ceil(Math.max.apply(null, temps) / 5) * 5, lo = Math.min(hi - 10, Math.floor(Math.min.apply(null, temps) / 5) * 5);
      var yt = function (v) { return T2 + TH * (hi - v) / (hi - lo); };
      [hi, (hi + lo) / 2, lo].forEach(function (v) {
        o += '<line x1="' + L + '" x2="' + (W - R) + '" y1="' + yt(v) + '" y2="' + yt(v) + '" style="stroke:var(--line)"/>';
        axis(W - R + 4, yt(v) + 3, "temp", fmt(v, 1));
      });
      axis(W - R + 4, T2 - 8, "temp", "°C");
    }
    if (has.heat) {
      [H1, H2].forEach(function (y, n) {
        o += '<line x1="' + L + '" x2="' + (W - R) + '" y1="' + y + '" y2="' + y + '" style="stroke:var(--line)"/>';
        axis(W - R + 4, y + 3, "heat", n ? "0" : "100 %");
      });
    }
    var step = d.minutes ? 120 : tEnd - t0 > 60 ? 20 : 10;
    for (var s = Math.ceil(t0 / step) * step; s <= tEnd; s += step)
      o += '<text x="' + x(s) + '" y="' + (H - 6) + '" text-anchor="middle">' +
        (d.minutes ? (s === 0 ? "now" : s / 60 + " min") : s + (s === 0 ? "" : " s")) + "</text>";
    if (t0 < 0 && !d.minutes) [[0, "start"], [d.end, "end"]].forEach(function (m) {
      o += '<line x1="' + x(m[0]) + '" x2="' + x(m[0]) + '" y1="' + (main ? T : T2) + '" y2="' + H2 + '" style="stroke:var(--mut);stroke-dasharray:2 3"/>' +
        '<text x="' + (x(m[0]) + 3) + '" y="' + ((main ? T : T2) + 9) + '">' + m[1] + "</text>";
    });
    // Step changes.
    // Step names and (history graphs) what ended the step before each line, under the time axis.
    var items = [];
    d.marks.forEach(function (m, n) {
      if (n > 0 && m[1] !== "Machine pre-infusion") items.push({ x: x(m[0]), name: m[1], why: d.why && d.why[n] });
    });
    var labels = stepLabels(items, main ? T : T2, H2, H + 4, 5.2, 12);
    o += labels.svg;
    // Series. Power holds its value until the next change; flow and pressure join their samples.
    function line(pts, ys, color, hold, dash) {
      var d = "", pen = false, prev = null;
      pts.forEach(function (p) {
        if (p[1] === null) { if (hold && pen) d += "L" + x(p[0]) + "," + ys(prev); pen = false; return; }
        if (pen && hold) d += "L" + x(p[0]) + "," + ys(prev);
        d += (pen ? "L" : "M") + x(p[0]) + "," + ys(p[1]);
        pen = true;
        prev = p[1];
      });
      if (hold && pen) d += "L" + x(tNow) + "," + ys(prev);
      return d ? '<path d="' + d + '" style="fill:none;stroke:' + color + ';stroke-width:' + (dash ? "1.5;stroke-dasharray:5 4" : 2) + ';stroke-linejoin:round"/>' : "";
    }
    o += line(d.power, function (v) { return yr(v, 100); }, COLORS.power, true);
    o += line(d.flow, function (v) { return yr(v, MAXF); }, COLORS.flow, false);
    o += line(d.bar, function (v) { return yr(v, MAXB); }, COLORS.bar, false);
    if (has.temp && d.target) o += line(d.target, yt, "var(--mut)", false, true);
    if (has.temp) o += line(d.temp, yt, COLORS.temp, false);
    if (has.heat) o += line(d.heat, function (v) { return H2 - HH * v / 100; }, COLORS.heat, true);
    if (items.length) o = o.replace('viewBox="0 0 ' + W + " " + H + '"', 'viewBox="0 0 ' + W + " " + (labels.bottom + 4) + '"');
    return o + '<g class="hov"></g></svg>';
  }
  function legendItem(c, label, v) {
    return '<span><span class="sw" style="background:' + c + '"></span>' + label + (v ? " <b>" + v + "</b>" : "") + "</span>";
  }
  function drawLive() {
    var el = liveEl(), body = el.querySelector(".body"), meta = el.querySelector(".meta");
    if (!live.has) {
      meta.textContent = "waiting for a shot";
      body.innerHTML = boilerHtml();
      drawHover();
      return;
    }
    meta.textContent = live.running ? "running · " + fmt(nowS(), 0) + " s" : "last shot · " + fmt(live.end, 1) + " s";
    var item = function (k, d, about) {
      var v = lastVal(live[k]);
      return v === null ? "" : legendItem(COLORS[k], NAMES[k], (about || "") + fmt(v, d) + " " + UNITS[k]);
    };
    body.innerHTML = liveSvg() + '<div class="legend">' +
      item("power", 0) + item("flow", 1) + item("bar", 1, "~") + item("temp", 1) + item("heat", 0) + "</div>" + boilerHtml();
    drawHover();
  }
  function listenLive() {
    if (!window.source) { setTimeout(listenLive, 500); return; }
    window.source.addEventListener("state", onState);
    drawLive();
    // Keep the time axis and held power line moving while a shot runs.
    setInterval(function () { if (live.running && !document.hidden) drawLive(); }, 1000);
  }

  function start() {
    css();
    listenLive();
    setTimeout(render, 1500);  // let the page open its own connections first
    // ESPHome builds its sections as entities arrive: keep trying to place the history box.
    var tries = 0, t = setInterval(function () { place(); if (observed || ++tries > 30) clearInterval(t); }, 1000);
    // Refresh now and then (profile choice, custom recipes, minimum, handover may change).
    setInterval(function () { if (!document.hidden) render(); }, 15000);
    document.addEventListener("visibilitychange", function () { if (!document.hidden) render(); });
  }
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", start);
  else start();
})();
