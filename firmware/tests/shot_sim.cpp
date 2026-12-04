// Offline shot simulator: runs a recipe through the firmware's own parser, step runner and
// pressure estimator against a simple model of the pump, puck and scale. No hardware needed.
//
//   g++ -std=c++17 -o /tmp/shot_sim tests/shot_sim.cpp
//   /tmp/shot_sim "Soak 8s 10 until +3g max 20s; Ramp-up 3s 10-100; Extraction 20s 100"
//   /tmp/shot_sim --out tests/sim-data.js "<recipe>"     # then open tests/sim_view.html
//
// The defaults roughly match a real Bambino shot (about 5 g in the cup at the handover and
// 2 g/s at full power). The model is rough. It's for checking how a recipe behaves (triggers, timing, stages, the pressure
// estimate), not for predicting a real shot. Run with --help for the options.
#include "../components/psm_pump/pump_curve.h"
#include "../components/shot_profiles/profile_runner.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using esphome::psm_pump::PressureEstimator;
using esphome::shot_profiles::ProfileParser;
using esphome::shot_profiles::ProfileRunner;
using esphome::shot_profiles::Step;

namespace {

struct Options {
  std::string recipe;
  std::string curve = "0:510,2:435,4:365,6:295,8:225,10:150,12:50,13.3:0";  // Ulka EP5FM (E5 min)
  std::string out;
  float min_power = 10;     // % raw
  float machine_pi = 8.4f;  // s of the machine's own pre-infusion (0 = handover Off)
  float pi_duty = 0.35f;    // how hard the pump works during it
  float handover = 0.3f;    // s of steady full power before the ESP32 takes over
  float puck0 = 6, puck1 = 10;  // puck conductance in ml/min per bar, at the start and after 30 s
  float wet = 2;            // ml the puck soaks up before anything reaches the cup
  float lag = 1.2f;         // s, puck and scale lag
  float stop = NAN;         // s after the press when the shot is stopped (default: profile end)
  bool scale = true;
};

void usage() {
  printf(
      "usage: shot_sim [options] \"<recipe>\"\n"
      "  --min P          minimum pump power, %% raw (10)\n"
      "  --pi S           machine pre-infusion, s (8.4; 0 = handover Off)\n"
      "  --handover S     steady full power before the handover, s (0.3)\n"
      "  --puck A:B       puck conductance in ml/min per bar at the start and after 30 s (6:10).\n"
      "                   Lower is a tighter puck. 20:20 is close to a pressurised basket\n"
      "  --wet ML         water the puck soaks up first (2)\n"
      "  --lag S          puck and scale lag (1.2)\n"
      "  --stop S         stop the shot this long after the press (default: when the profile ends)\n"
      "  --no-scale       run without a scale (timed steps, no grams, no pressure estimate)\n"
      "  --curve C        pump curve, \"bar:ml/min,...\" (Ulka EP5FM)\n"
      "  --out FILE.js    write the shot for tests/sim_view.html\n");
}

// Full-power pump flow (ml/min) at pressure p, from the curve.
float flow_at(const std::vector<std::pair<float, float>> &c, float p) {
  if (p <= c.front().first)
    return c.front().second;
  for (size_t i = 1; i < c.size(); i++)
    if (p <= c[i].first)
      return c[i - 1].second + (c[i].second - c[i - 1].second) * (p - c[i - 1].first) / (c[i].first - c[i - 1].first);
  return 0;
}

// Pressure where the pump (duty x curve) and the puck (k x P) pass the same flow.
float balance(const std::vector<std::pair<float, float>> &c, float duty, float k) {
  float lo = 0, hi = c.back().first;
  for (int i = 0; i < 40; i++) {
    const float m = (lo + hi) / 2;
    if (duty * flow_at(c, m) > k * m)
      lo = m;
    else
      hi = m;
  }
  return lo;
}

std::string json_str(const std::string &s) {
  std::string o = "\"";
  for (char ch : s) {
    if (ch == '"' || ch == '\\')
      o += '\\';
    o += ch;
  }
  return o + "\"";
}

std::string fmt(float v, int dec) {
  if (std::isnan(v))
    return "null";
  char b[24];
  snprintf(b, sizeof(b), "%.*f", dec, v);
  return b;
}

}  // namespace

int main(int argc, char **argv) {
  Options o;
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    auto next = [&]() -> const char * {
      if (i + 1 >= argc) {
        usage();
        exit(2);
      }
      return argv[++i];
    };
    if (a == "--help" || a == "-h") {
      usage();
      return 0;
    } else if (a == "--min") {
      o.min_power = atof(next());
    } else if (a == "--pi") {
      o.machine_pi = atof(next());
    } else if (a == "--handover") {
      o.handover = atof(next());
    } else if (a == "--puck") {
      const char *s = next();
      o.puck0 = atof(s);
      const char *c = strchr(s, ':');
      o.puck1 = c ? atof(c + 1) : o.puck0;
    } else if (a == "--wet") {
      o.wet = atof(next());
    } else if (a == "--lag") {
      o.lag = atof(next());
    } else if (a == "--stop") {
      o.stop = atof(next());
    } else if (a == "--no-scale") {
      o.scale = false;
    } else if (a == "--curve") {
      o.curve = next();
    } else if (a == "--out") {
      o.out = next();
    } else if (!a.empty() && a[0] == '-') {
      usage();
      return 2;
    } else {
      o.recipe = a;
    }
  }
  if (o.recipe.empty()) {
    usage();
    return 2;
  }

  std::vector<Step> steps;
  std::string err;
  if (!ProfileParser::parse(o.recipe, steps, err)) {
    printf("Recipe error: %s\n", err.c_str());
    return 1;
  }
  std::vector<std::pair<float, float>> curve;
  for (const char *s = o.curve.c_str(); *s;) {
    char *e;
    const float bar = strtof(s, &e);
    if (*e != ':') {
      printf("Bad curve\n");
      return 1;
    }
    const float q = strtof(e + 1, &e);
    curve.emplace_back(bar, q);
    s = *e == ',' ? e + 1 : e;
  }
  const float dt = 0.02f;  // the firmware's control interval
  const float probe_duty = 1.0f / 30.0f;  // at power 0, one cycle every 0.5 s (60 Hz)
  ProfileRunner runner;
  PressureEstimator est(o.curve.c_str(), 2.0f, 30.0f, 1.0f);
  bool handed = o.machine_pi <= 0;
  float handover_t = handed ? 0 : NAN, full_for = 0;
  if (handed) {
    runner.start(steps);
    est.start();
  }
  float soaked = 0, cup_flow = 0, weight = 0, stop_t = o.stop;
  std::string phase = handed ? "" : "Machine pre-infusion";
  std::vector<std::pair<float, std::string>> marks;
  if (!handed)
    marks.emplace_back(0.0f, phase);
  std::vector<std::pair<std::string, float>> stages;  // name, grams
  float stage_w0 = 0;
  std::string stage = handed ? "" : "Machine PI";
  std::vector<float> tr_power, tr_flow, tr_bar;
  float next_sample = 0, bar = NAN, peak_bar = NAN, w_handover = NAN, power_sum = 0;
  int power_n = 0;

  float t = 0;
  for (; t < 100.0f; t += dt) {
    const bool scale_ok = o.scale && t >= 1.0f;  // the firmware ignores the first second (tare)
    const float net_w = scale_ok ? std::round(weight * 10) / 10 : NAN;
    const float flow = scale_ok ? std::round(cup_flow / 60.0f * 100) / 100 : NAN;
    float shown, duty;
    std::string ph;
    if (!handed) {
      shown = 100;
      const bool full = t >= o.machine_pi;
      duty = full ? 1.0f : o.pi_duty;
      if (full)
        full_for += dt;
      ph = "Machine pre-infusion";
      if (full_for >= o.handover) {
        handed = true;
        handover_t = t;
        w_handover = net_w;
        runner.start(steps);
        est.start();
      }
    }
    if (handed) {
      const float ts = t - handover_t;
      const float rel = runner.update(ts, net_w, flow);
      shown = rel > 0 ? std::fmax(o.min_power, std::fmin(rel, 100.0f)) : 0;  // never below Minimum pump power
      duty = shown > 0 ? shown / 100.0f : probe_duty;
      power_sum += shown;
      power_n++;
      ph = runner.step_name();
      bar = est.update(dt, shown / 100.0f, flow, net_w, ts);
      if (!std::isnan(bar) && (std::isnan(peak_bar) || bar > peak_bar))
        peak_bar = bar;
    }
    if (ph != phase) {
      phase = ph;
      marks.emplace_back(t, ph);
      if (!stage.empty() && !std::isnan(net_w))
        stages.emplace_back(stage, std::fmax(0.0f, net_w - stage_w0));
      stage = ph;
      stage_w0 = std::isnan(net_w) ? 0 : net_w;
    }
    // Pump, puck and cup.
    const float k = o.puck0 + (o.puck1 - o.puck0) * std::fmin(1.0f, t / 30.0f);
    const float p = balance(curve, duty, k);
    const float pumped = duty * flow_at(curve, p);  // ml/min
    float into_cup = 0;
    if (soaked < o.wet)
      soaked += pumped / 60.0f * dt;
    else
      into_cup = pumped;
    cup_flow += (into_cup - cup_flow) * dt / o.lag;
    weight += cup_flow / 60.0f * dt;
    if (t + 1e-4f >= next_sample) {
      tr_power.push_back(shown);
      tr_flow.push_back(flow);
      tr_bar.push_back(bar);
      next_sample += 0.5f;
    }
    // Stop at --stop, or by default once the last step has run its time.
    if (!std::isnan(stop_t) && t >= stop_t)
      break;
    if (std::isnan(stop_t) && handed && runner.step_index() + 1 == steps.size())
      stop_t = t + (steps.back().seconds > 0 ? steps.back().seconds : 20.0f);  // untimed last step: 20 s
  }
  const float stop_w = weight;
  // Drips after the pump stops: the cup flow dies away.
  float final_w = weight, f = cup_flow;
  for (float s = 0; s < 30; s += dt) {
    f -= f * dt / 2.5f;
    final_w += f / 60.0f * dt;
  }
  if (!stage.empty() && o.scale)
    stages.emplace_back(stage, std::fmax(0.0f, stop_w - stage_w0));

  // Report.
  printf("Recipe: %s\n", o.recipe.c_str());
  printf("Minimum %.0f %%, machine pre-infusion %.1f s, handover %.1f s, puck %.0f->%.0f ml/min/bar%s\n\n",
         o.min_power, o.machine_pi, o.handover, o.puck0, o.puck1, o.scale ? "" : ", no scale");
  for (auto &m : marks)
    printf("  %5.1f s  %s\n", m.first, m.second.c_str());
  printf("  %5.1f s  stopped\n\n", t);
  if (o.scale) {
    printf("Yield %.1f g at the stop, %.1f g after the drips", stop_w, final_w);
    if (!std::isnan(peak_bar))
      printf(", peak estimated pressure %.1f bar", peak_bar);
    printf("\nStages:");
    for (auto &s : stages)
      printf("  %s %.1fg", s.first == "Machine pre-infusion" ? "Machine PI" : s.first.c_str(), s.second);
    printf("\n");
  }
  const std::string notes = runner.notes();
  printf("Triggers: %s\n", notes.empty() ? "none" : notes.c_str());

  if (!o.out.empty()) {
    FILE *fp = fopen(o.out.c_str(), "w");
    if (!fp) {
      printf("Can't write %s\n", o.out.c_str());
      return 1;
    }
    std::string st;
    for (auto &s : stages) {
      if (!st.empty())
        st += "|";
      st += (s.first == "Machine pre-infusion" ? std::string("Machine PI") : s.first) + ":" + fmt(s.second, 1);
    }
    std::string j = "var SIM = {\"recipe\":" + json_str(o.recipe) + ",\"shot\":{\"n\":1,\"t\":0,\"d\":" + fmt(t, 1) +
                    ",\"pi\":" + (std::isnan(handover_t) || o.machine_pi <= 0 ? "null" : fmt(handover_t, 1)) +
                    ",\"g\":" + (o.scale ? fmt(final_w, 1) : "null") + ",\"gs\":" + (o.scale ? fmt(stop_w, 1) : "null") +
                    ",\"gh\":" + fmt(w_handover, 1) + ",\"avg\":" + (power_n ? fmt(power_sum / power_n, 0) : "null") +
                    ",\"min\":" + fmt(o.min_power, 0) + ",\"p\":\"Simulated\",\"st\":" + json_str(st) +
                    ",\"tr\":" + json_str(notes) + "},\"trace\":{\"n\":1,\"dt\":0.5,";
    auto arr = [&](const char *name, const std::vector<float> &v, int dec) {
      j += std::string("\"") + name + "\":[";
      for (size_t i = 0; i < v.size(); i++)
        j += (i ? "," : "") + fmt(v[i], dec);
      j += "],";
    };
    arr("power", tr_power, 0);
    arr("flow", tr_flow, 2);
    arr("bar", tr_bar, 1);
    j += "\"marks\":[";
    for (size_t i = 0; i < marks.size(); i++)
      j += (i ? ",[" : "[") + fmt(marks[i].first, 1) + "," + json_str(marks[i].second) + "]";
    j += "]}};\n";
    fputs(j.c_str(), fp);
    fclose(fp);
    printf("\nWrote %s. Open tests/sim_view.html to see it on the web page.\n", o.out.c_str());
  }
  return 0;
}
