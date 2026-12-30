// Host test: the firmware's heater logic, mode switch and screen timer against simulated boilers.
//   g++ -std=c++17 -o /tmp/ht tests/heater_test.cpp && /tmp/ht
#include <cstdio>
#include <cstring>
#include "../scale_shot.h"
#include "../components/boiler_heater/mode_switch.h"
#include "../screen_timer.h"
#include "boiler_model.h"
using namespace esphome::boiler_heater;

// The DeLonghi ECP3630, as in machines/delonghi-ecp3630.yaml
static BoilerConfig machine() {
  BoilerConfig c;
  c.heat_rate = 0.95f;
  return c;
}
static const Gains TUNED{22, 0.02f, 400};
static const BoilerConfig LIMITS;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

// Heater logic + boiler + clock. Targets: 108 C brew, 130 C steam.
template <class B> struct RigT {
  Heater h;
  B b;
  uint32_t t;  // ms
  bool knob = true, probe = true, pump = false, stuck = false;
  long onTicks = 0;  // times the SSR was on
  double peak = 0;

  explicit RigT(uint32_t start = 0) : t(start) { h.configure(machine()); h.targets(108, 130); h.gains(TUNED); }
  bool press(Mode m) { return h.select(m, t); }
  void run(double seconds) {
    for (long i = 0; i < seconds * 20; i++, t += 50) {
      if (step_++ % 20 == 0) h.sample(probe ? std::floor(b.sensor * 4) / 4 : NAN, t);
      const bool on = h.tick(t);
      onTicks += on;
      b.step(0.05, knob && (on || stuck), pump);
      peak = std::max(peak, b.sensor);
    }
  }
  // Past the start-up pause, then the button
  void start(Mode m) { run(3); CHECK(press(m)); }
  void shot(int seconds) { pump = true; run(seconds); pump = false; }
  void checkStaysOff(double seconds) {
    const long before = onTicks;
    CHECK(!h.tick(t));
    run(seconds);
    CHECK(onTicks == before);
    CHECK(h.mode() == Mode::Off);
  }
  bool near(double c, double within) const { return std::fabs(b.sensor - c) < within; }

 private:
  long step_ = 0;
};
using Rig = RigT<Boiler>;
using FittedRig = RigT<FittedBoiler>;

// A partly empty boiler heats about 1.5 times as fast: Brew must still stop heating in time.
static void fastBoilerDoesNotOvershootMuch() {
  FittedRig r;
  r.b.rate = 1.45;
  r.start(Mode::Brew);
  r.run(400);
  printf("fast-heating boiler: brew peak %.1f\n", r.peak);
  CHECK(r.peak < 117);
  CHECK(r.near(108, 2));
}

// ---- Always off unless asked ----
static void neverHeatsByItself() { Rig r; r.checkStaysOff(3600); }
static void ignoresButtonsAtStartUp() {
  Rig r;
  r.run(1);
  CHECK(!r.press(Mode::Brew));
  CHECK(!r.press(Mode::Steam));
  r.checkStaysOff(600);
}
static void restartWhileHotIsOff() {
  Rig r;
  r.start(Mode::Brew);
  r.run(900);
  CHECK(r.near(108, 4));
  Heater restarted;
  CHECK(restarted.mode() == Mode::Off);
  CHECK(!restarted.tick(r.t));
}
static void offIsImmediate() {
  for (Mode m : {Mode::Brew, Mode::Steam, Mode::Autotune}) {
    Rig r;
    r.start(m);
    r.run(10);
    CHECK(r.press(Mode::Off));
    r.checkStaysOff(1800);
    CHECK(r.h.fault() == Fault::None);
  }
}

// ---- Brew ----
static void brewHoldsTemperature() {
  Rig r;
  r.start(Mode::Brew);
  int ready = 0;
  for (int s = 1; s <= 600; s++) { r.run(1); if (!ready && r.h.ready()) ready = s; }
  printf("brew: ready after %d s, peak %.1f, settled %.1f\n", ready, r.peak, r.b.sensor);
  CHECK(ready > 0);
  CHECK(r.peak < 122);
  CHECK(r.near(108, 3));
  r.peak = 0;
  r.shot(30);
  r.run(240);
  CHECK(r.peak < 118);
}
static void fastHeatReturnsAfterFlush() {
  for (float below : {7.0f, 30.0f}) {
    Rig r;
    r.h.fastBelow(below);
    r.start(Mode::Brew);
    r.run(700);
    r.pump = true;
    bool full = false;
    int s = 0;
    for (; s < 400 && (s < 30 || !r.near(108, 2)); s++) {
      if (s == 30) r.pump = false;
      r.run(1);
      full |= r.h.duty() == 1;
    }
    printf("30 s flush, fast heat below %.0f: recovered %d s after it\n", below, s - 30);
    CHECK(full == (below < 10));
    CHECK(r.peak < 122);
    r.press(Mode::Off);
    r.b.set(60);
    r.checkStaysOff(300);  // however cold
  }
}
static void survivesClockWrap() {
  Rig r(4294967296ull - 600000);
  r.start(Mode::Brew);
  r.run(900);
  CHECK(r.h.ready());
}

// ---- Steam ----
static void steamIsOnOffAndCapped() {
  Rig r;
  r.h.targets(108, 200);  // more than allowed
  r.start(Mode::Steam);
  r.run(300);
  long on = 0, off = 0;
  for (int s = 0; s < 360; s++) {
    if (s % 60 == 0) r.press(Mode::Steam);
    r.run(1);
    CHECK(r.h.duty() == 0 || r.h.duty() == 1);
    (r.h.duty() == 1 ? on : off)++;
  }
  printf("steam at its limit: peak %.1f\n", r.peak);
  CHECK(on > 0 && off > 0);
  CHECK(r.near(LIMITS.steam_max, 9));
  CHECK(r.peak < LIMITS.trip - 3);
  CHECK(r.h.fault() == Fault::None);
}
static void steamThenBrew() {
  Rig r;
  r.start(Mode::Steam);
  r.run(400);
  CHECK(r.press(Mode::Brew));
  r.run(1200);
  CHECK(r.h.mode() == Mode::Brew);
  CHECK(r.h.fault() == Fault::None);
}

// ---- Time limits ----
static void brewTimeLimit() {
  Rig r;
  r.start(Mode::Brew);
  r.run(1500);
  CHECK(r.press(Mode::Brew));  // pressed again: 30 minutes from now
  r.run(1790);
  CHECK(r.h.mode() == Mode::Brew);
  r.run(20);
  r.checkStaysOff(600);
}
static void steamTimeLimit() {
  Rig r;
  r.start(Mode::Steam);
  while (!r.h.ready() && r.t < 600000) r.run(1);
  r.run(590);
  CHECK(r.h.mode() == Mode::Steam);
  r.run(20);
  r.checkStaysOff(3600);  // Off, not back to Brew
}
static void steamNeverReadyTimeLimit() {
  Rig r;
  r.b.set(100);
  r.start(Mode::Steam);
  auto hold = [&](int s) { while (s--) { r.b.set(100); r.run(1); } };
  hold(1180);
  CHECK(r.h.mode() == Mode::Steam);
  hold(30);
  CHECK(r.h.mode() == Mode::Off);
  CHECK(r.h.fault() == Fault::None);
}

// ---- Faults ----
static void sensorLost() {
  for (Mode m : {Mode::Brew, Mode::Autotune}) {
    Rig r;
    r.start(m);
    r.run(12);
    r.probe = false;
    r.run(1.05);
    const long before = r.onTicks;
    r.run(5);
    CHECK(r.onTicks == before);
    CHECK(r.h.fault() == Fault::Sensor);
    CHECK(!r.press(Mode::Brew));
    r.probe = true;
    r.run(2);
    r.checkStaysOff(600);  // sensor back: still Off
    CHECK(r.press(Mode::Brew));
    CHECK(r.h.fault() == Fault::None);
  }
}
static void readingsStop() {
  Rig r;
  r.start(Mode::Brew);
  for (int i = 0; i < 100; i++) r.h.tick(r.t += 50);
  CHECK(!r.h.tick(r.t));
  CHECK(r.h.fault() == Fault::Sensor);
}
static void knobOff() {
  Rig r;
  r.knob = false;
  r.start(Mode::Brew);
  r.run(100);
  CHECK(r.h.fault() == Fault::NotHeating);
  r.knob = true;
  r.checkStaysOff(600);  // turning the knob on later does not heat
}
static void stuckSsr() {
  Rig r;
  r.stuck = true;
  r.run(120);
  CHECK(r.h.fault() == Fault::StuckOn);
  CHECK(!r.press(Mode::Brew));
  CHECK(r.onTicks == 0);
}
// Readings from a real machine whose probe reading jumps about, heater off.
static const float JUMPY[] = {
    19, 23.2, 19, 21.5, 13.5, 21.5, 22.8, 23, 23, 23, 22.8, 22.8, 23.2, 23.2, 23.2, 23.2, 23, 23.5, 23.2, 23.5,
    23.2, 23.2, 22.8, 23.2, 22.8, 24, 22.8, 23.2, 22.8, 23.2, 22.8, 23, 22.8, 23, 20, 23.2, 20, 23, 18.8, 23,
    15, 23.2, 18.2, 23.2, 23, 24, 24, 24, 23.8, 23.8, 21.5, 23.8, 20.2, 23.8, 16, 23, 18.8, 23, 21.2, 23.2,
    23, 23.8, 23, 24, 23.2, 24, 23.2, 23.8, 20.8, 23.5, 22.8, 22.8, 19, 19, 17.5, 23, 14, 23.2, 23.2, 23.5,
    23.5, 23.5, 23.2, 23.5, 23.8, 23.8, 23.8, 22.8, 20.5, 20.5, 18.8, 23.2, 18.8, 23.5, 23.5, 23.5, 23.2, 23.2, 22.8, 23,
    22.8, 23, 22.8, 23.2, 22.5, 23.8, 20.8, 23.5, 22.2, 23.5, 22.2, 23.5, 22.2, 24, 22.2, 23.5, 23, 23, 22.8, 20.5,
    20.5, 21.2, 21.2, 22.5, 16.2, 22.5, 16.2, 22.5, 19.5, 22.5, 23.2, 23.2, 23.2, 23.2, 22.8, 23.5, 22.8, 23.5, 20.8, 23.5,
    20.8, 22.5, 13.8, 22.5, 23.2, 23.2, 23.2, 23.2, 23.2, 23.8};
static constexpr int JUMPY_COUNT = sizeof(JUMPY) / sizeof(JUMPY[0]);
static void jumpySensorIsNotAStuckSsr() {
  Rig r;
  r.run(60);
  for (float x : JUMPY) {
    r.h.sample(x, r.t);
    for (int i = 0; i < 20; i++, r.t += 50) CHECK(!r.h.tick(r.t));
  }
  CHECK(r.h.fault() == Fault::None);
  for (float x : {23.f, 13.5f, 13.5f, 13.5f, 23.f, 23.f, 23.f, 23.f}) {  // several low readings in a row
    r.h.sample(x, r.t);
    r.t += 1000;
  }
  CHECK(r.h.fault() == Fault::None);
}
static void stuckSsrWithAJumpySensor() {
  Rig r;
  r.run(60);
  int s = 0;
  for (; s < 90 && r.h.fault() == Fault::None; s++) {
    r.h.sample(JUMPY[s % JUMPY_COUNT] + s * 0.95f, r.t);  // the same noise on a boiler warming at full power
    for (int i = 0; i < 20; i++, r.t += 50) r.h.tick(r.t);
  }
  printf("stuck SSR, jumpy sensor: noticed after %d s\n", s);
  CHECK(r.h.fault() == Fault::StuckOn);
  CHECK(s < 40);
}
// A probe that jumps by a quarter to half a degree must not hold the boiler above its target.
template <class R> static void jumpyProbeHoldsTheTarget(const char *boiler) {
  R r;
  r.start(Mode::Brew);
  r.run(600);
  static const float NOISE[] = {0, .25f, -.25f, 0, .5f, 0, -.5f, .25f, 0, 0, -.25f, .5f, -.25f};
  double sum = 0;
  int n = 0;
  for (int s = 0; s < 1200; s++) {
    r.h.sample(std::floor((r.b.sensor + 1.5 * NOISE[(s * 5 + s / 7) % 13]) * 4) / 4, r.t);
    for (int i = 0; i < 20; i++, r.t += 50) r.b.step(0.05, r.h.tick(r.t), false);
    if (s >= 600) { sum += r.b.sensor; n++; }
  }
  printf("jumpy probe, %s boiler: brew held at %.1f\n", boiler, sum / n);
  CHECK(std::fabs(sum / n - 108) < 0.6);
}
static void tooHot() {
  Rig r;
  r.b.set(160);
  r.run(5);
  CHECK(r.h.fault() == Fault::OverTemp);
  CHECK(!r.press(Mode::Steam));
}
static void badSettings() {
  { Rig r; r.h.gains({NAN, 1, 1}); r.start(Mode::Brew); r.run(60); CHECK(r.onTicks == 0); }
  { Rig r; r.h.targets(NAN, NAN); r.start(Mode::Brew); r.run(60); CHECK(r.onTicks == 0); }
}

// ---- Autotune ----
template <class R> static void autotuneThenBrew(const char *boiler) {
  R r;
  Gains g;
  r.start(Mode::Autotune);
  int s = 0;
  while (r.h.mode() == Mode::Autotune && s < 200) { r.run(1); s++; }
  CHECK(!strcmp(r.h.status(), "Autotune done"));
  CHECK(r.h.tuned(g));
  CHECK(!r.h.tuned(g));  // reported once
  CHECK(g.ok());
  r.checkStaysOff(900);
  CHECK(r.peak < 110);
  CHECK(r.h.fault() == Fault::None);  // coasting upwards afterwards is not a stuck SSR
  r.h.gains(g);
  CHECK(r.press(Mode::Brew));
  r.run(1200);
  r.press(Mode::Brew);
  r.shot(30);
  r.run(300);
  printf("autotune, %s boiler: %d s -> Kp %.1f Ki %.3f Kd %.1f; then brew peak %.1f, settled %.1f\n", boiler, s, g.kp, g.ki, g.kd, r.peak, r.b.sensor);
  CHECK(r.peak < 125);
  CHECK(r.near(108, 3));
}
static void autotuneRefusedWhenHot() {
  Rig r;
  Gains g;
  r.start(Mode::Brew);
  r.run(200);
  CHECK(!r.press(Mode::Autotune));
  CHECK(r.h.mode() == Mode::Off);
  CHECK(!r.h.tuned(g));
}
static void autotuneWithoutHeatFails() {
  Rig r;
  Gains g;
  r.knob = false;
  r.start(Mode::Autotune);
  r.run(130);
  CHECK(r.h.mode() == Mode::Off);
  CHECK(!r.h.tuned(g));
}

// ---- ON-OFF-ON switch ----
struct SwitchRig : Rig {
  ModeSwitch sw;
  bool bottom = false, top = false;  // contacts
  void go(double seconds) {
    for (int i = 0; i < seconds * 20; i++) {
      Mode to;
      if (sw.moved(bottom, top, t, to)) press(to);
      run(0.05);
    }
  }
  void put(Mode m, double seconds) { bottom = m == Mode::Brew; top = m == Mode::Steam; go(seconds); }
};
static void switchSelects() {
  SwitchRig r;
  r.put(Mode::Off, 5);
  CHECK(r.h.mode() == Mode::Off && r.onTicks == 0);
  for (Mode m : {Mode::Brew, Mode::Steam, Mode::Off, Mode::Steam, Mode::Off, Mode::Brew, Mode::Off}) {
    r.put(m, 0.5);
    CHECK(r.h.mode() == m);
  }
  r.checkStaysOff(60);
}
static void switchLeftOnAtStartUp() {
  for (Mode m : {Mode::Brew, Mode::Steam}) {
    SwitchRig r;
    r.put(m, 600);
    CHECK(r.h.mode() == Mode::Off && r.onTicks == 0);
    r.put(m == Mode::Brew ? Mode::Steam : Mode::Brew, 60);  // not through a settled middle: still ignored
    CHECK(r.h.mode() == Mode::Off && r.onTicks == 0);
    r.put(Mode::Off, 1);
    r.put(m, 1);
    CHECK(r.h.mode() == m);
  }
}
static void switchAndPageLatestWins() {
  SwitchRig r;
  r.put(Mode::Off, 5);
  r.put(Mode::Brew, 5);
  r.press(Mode::Off);  // Off on the page, switch still at Brew
  r.go(600);
  CHECK(r.h.mode() == Mode::Off);
  r.press(Mode::Steam);
  r.go(5);
  CHECK(r.h.mode() == Mode::Steam);
  r.put(Mode::Off, 1);
  CHECK(r.h.mode() == Mode::Off);
}
static void switchStaysOffAfterTimeLimitAndFault() {
  SwitchRig r;
  r.put(Mode::Off, 5);
  r.put(Mode::Brew, 1900);
  CHECK(r.h.mode() == Mode::Off);
  r.put(Mode::Off, 1);
  r.put(Mode::Brew, 5);
  CHECK(r.h.mode() == Mode::Brew);
  r.probe = false;
  r.go(5);
  r.probe = true;
  r.go(60);
  CHECK(r.h.mode() == Mode::Off);
}
static void switchBounceAndBadWiring() {
  SwitchRig r;
  r.put(Mode::Off, 5);
  for (int i = 0; i < 20; i++) r.put(i % 2 ? Mode::Off : Mode::Brew, 0.05);
  CHECK(r.h.mode() == Mode::Off);
  r.put(Mode::Brew, 1);
  CHECK(r.h.mode() == Mode::Brew);
  r.bottom = r.top = true;  // both contacts at once
  r.go(1);
  CHECK(r.h.mode() == Mode::Off);
}

// ---- PID by itself ----
static void pidLimitsAndWindup() {
  Pid p;
  p.gains({10, 1, 0});
  uint32_t t = 0;
  float out = 0;
  for (int i = 0; i < 500; i++) out = p.update(200, 20, 0, t += 1000);
  CHECK(out == Pid::OUT_MAX);
  for (int i = 0; i < 3; i++) out = p.update(200, 210, 0, t += 1000);
  CHECK(out == 0);  // no built-up integral keeping it on
  p.restart();
  CHECK(p.update(100, 99, 50, t += 1000) == 61);  // Kp*1 + Ki*1 + extra
}

// ---- Screen timer ----
static void screenTurnsOffAndWakes() {
  evf::ScreenTimer s;
  uint32_t t = 0xFFFFFFFFu - 5 * MINUTE;  // the clock wraps part way
  CHECK(s.on(false, 0, 10, t));
  t += 10 * MINUTE - 1; CHECK(s.on(false, 0, 10, t));
  t += 1; CHECK(!s.on(false, 0, 10, t));
  t += 0xFFFFFFFFu - 9 * MINUTE; CHECK(!s.on(false, 0, 10, t));  // 49 days later
  CHECK(s.on(false, 1, 10, t));  // controls touched
  t += 11 * MINUTE; CHECK(!s.on(false, 1, 10, t));
  CHECK(s.on(false, 1, 0, t));  // 0 = never off
  t += 500 * MINUTE; CHECK(s.on(false, 1, 0, t));
  t += MINUTE; CHECK(s.on(false, 1, 10, t));
  t += 11 * MINUTE; CHECK(!s.on(false, 1, 10, t));
  for (int i = 0; i < 30; i++) { CHECK(s.on(true, 1, 10, t)); t += MINUTE; }  // busy: heating, a shot or a fault
  CHECK(s.on(false, 1, 10, t));
  t += 10 * MINUTE; CHECK(!s.on(false, 1, 10, t));
}

// ---- Limits come from the machine file ----
static void machineLimitsApply() {
  Rig r;
  BoilerConfig c = machine();
  c.brew_max = 100;
  c.trip = 120;
  r.h.configure(c);
  r.start(Mode::Brew);
  r.run(600);
  CHECK(r.near(100, 3));
  r.b.set(121);
  r.run(5);
  CHECK(r.h.fault() == Fault::OverTemp && r.h.mode() == Mode::Off);
}

// ---- Shot heating ----
struct ShotRig : FittedRig {
  evf::ScaleShot shot;
  double cup = 0;
  float timer = NAN;
  bool scale = true;
  explicit ShotRig(float share) {
    h.targets(111, 135);
    h.shotHeating(share, 93);
    start(Mode::Brew);
    pour(700, 0, 0);
  }
  void pour(double seconds, double in, double out) {  // g/s into the boiler, g/s into the cup
    b.flow = in;
    for (int i = 0; i < seconds * 4; i++) {
      const float weight = scale ? std::floor(cup * 10) / 10 : NAN;
      shot.update(weight, timer, h.mode() == Mode::Brew, t);  // as features/scale-shots.yaml does
      h.coffee(shot.active() ? shot.grams() : NAN);
      run(0.25);
      cup += out / 4;
      lowest = std::min(lowest, b.body);
    }
    b.flow = 0;
  }
  // 6 s of pump, an 8 s pause, then the rest
  void routine() { lowest = 999; pour(5, 3, 0); pour(1, 3, 0.6); pour(8, 0, 0.1); pour(27, 1.33, 1.3); }
  double lowest = 999;
};
static void shotHeatingHalvesTheDrop() {
  double drop[2];
  for (int on : {0, 1}) {
    ShotRig r(on);
    const double before = r.b.body;
    r.peak = 0;
    r.routine();
    drop[on] = before - r.lowest;
    r.pour(180, 0, 0);
    printf("shot heating %s: water drops %.1f, peak after %.1f\n", on ? "on" : "off", drop[on], r.peak - 18);
    CHECK(r.peak < 111 + 3);
    CHECK(r.h.fault() == Fault::None);
  }
  CHECK(drop[1] < drop[0] * 0.7);
}
static void shotHeatingNeedsAShot() {
  // Off, and on but idle: the same heating, step for step.
  ShotRig off(0), idle(1);
  CHECK(off.onTicks == idle.onTicks);
  // A cup put down, a tare and a lift are not a shot.
  const long before = idle.onTicks;
  for (double w : {180.0, 0.0, -180.0, 0.0}) { idle.cup = w; idle.pour(10, 0, 0); off.pour(10, 0, 0); }
  CHECK(idle.onTicks - before == off.onTicks - before);
}
// Without a scale it is plain PID: the same heating through a whole shot, and it still gets ready again.
static void shotHeatingWithoutAScale() {
  ShotRig off(0), on(1);
  off.scale = on.scale = false;
  for (ShotRig *r : {&off, &on}) { r->routine(); r->pour(240, 0, 0); CHECK(r->h.ready()); }
  CHECK(off.onTicks == on.onTicks);
  CHECK(off.b.sensor == on.b.sensor);
}
static void shotHeatingStops() {
  for (int how = 0; how < 3; how++) {
    ShotRig r(1.5f);
    r.pour(6, 3, 0.6);
    CHECK(r.h.duty() > 0.3f);
    if (how == 0) { CHECK(r.press(Mode::Off)); r.checkStaysOff(600); continue; }
    if (how == 1) r.scale = false;     // scale gone
    if (how == 2) r.timer = 1;         // its timer left running, nothing in the cup
    r.peak = 0;
    r.pour(300, 0, 0);
    CHECK(r.peak < 111 + 5);
    CHECK(r.near(111, 2));
  }
  ShotRig steam(1.5f);
  CHECK(steam.press(Mode::Steam));
  steam.pour(3, 0, 0.6);
  CHECK(steam.h.fault() == Fault::None);
}

int main() {
  fastBoilerDoesNotOvershootMuch();
  neverHeatsByItself();
  ignoresButtonsAtStartUp();
  restartWhileHotIsOff();
  offIsImmediate();
  brewHoldsTemperature();
  fastHeatReturnsAfterFlush();
  survivesClockWrap();
  steamIsOnOffAndCapped();
  steamThenBrew();
  brewTimeLimit();
  steamTimeLimit();
  steamNeverReadyTimeLimit();
  sensorLost();
  readingsStop();
  knobOff();
  stuckSsr();
  jumpySensorIsNotAStuckSsr();
  jumpyProbeHoldsTheTarget<Rig>("guessed");
  jumpyProbeHoldsTheTarget<FittedRig>("fitted");
  stuckSsrWithAJumpySensor();
  tooHot();
  badSettings();
  autotuneThenBrew<Rig>("guessed");
  autotuneThenBrew<FittedRig>("fitted");
  autotuneRefusedWhenHot();
  autotuneWithoutHeatFails();
  switchSelects();
  switchLeftOnAtStartUp();
  switchAndPageLatestWins();
  switchStaysOffAfterTimeLimitAndFault();
  switchBounceAndBadWiring();
  pidLimitsAndWindup();
  screenTurnsOffAndWakes();
  machineLimitsApply();
  shotHeatingHalvesTheDrop();
  shotHeatingNeedsAShot();
  shotHeatingWithoutAScale();
  shotHeatingStops();
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
