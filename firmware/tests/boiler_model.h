// Simulated boilers for the tests. Call step() with a small time step; read sensor.
#pragma once
#include <vector>

// A guessed two-part boiler: quick to respond. Good for exercising the logic.
struct Boiler {
  double shell = 22, water = 22, sensor = 22;  // C
  void set(double c) { shell = water = sensor = c; }
  void step(double dt, bool heater, bool pump) {
    const double toWater = 30 * (shell - water);                               // W
    const double refill = pump ? 2.0 * 4.18 * (water - 22) : 0;                // 2 g/s of cold water
    shell += dt * ((heater ? 1100 : 0) - toWater - 1.0 * (shell - 22)) / 300;  // J/K
    water += dt * (toWater - refill) / 460;
    sensor += dt * (shell - sensor) / 2;                                       // sensor lag
  }
};

// Fitted to recordings of a DeLonghi ECP3630: heat reaches the sensor about 30 s late.
struct FittedBoiler {
  double rate = 0.9733;  // C/s at full power. A partly empty boiler: about 1.45
  double body = 25, sensor = 25, heat = 0;
  double flow = 0, cold = 0;  // g/s of cold water drawn in
  std::vector<char> delay = std::vector<char>(60, 0);  // 3 s at 0.05 s a step
  size_t at = 0;
  void set(double c) { body = sensor = c; }
  void step(double dt, bool heater, bool pump) {
    const bool on = delay[at];
    delay[at] = heater;
    at = (at + 1) % delay.size();
    cold += dt * (flow - cold) / 4;
    heat += dt * ((on ? 1 : 0) - heat) / 13.17;
    body += dt * (rate * heat - 0.0007 * (rate / 0.9733) * (body - 22) - (pump ? 0.25 : 0) -
                  cold * 4.18 * (body > 41 ? body - 41 : 0) * rate / 1100);  // the water is 18 C below the sensor and goes in at 23 C
    sensor += dt * (body - sensor) / 17.83;
  }
};
