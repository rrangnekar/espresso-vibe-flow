// Host test for scale_shot.h: g++ -std=c++17 -o /tmp/ss firmware/tests/scale_shot_test.cpp && /tmp/ss
#include <cstdio>
#include "../scale_shot.h"
using evf::ScaleShot;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

struct Rig {
  ScaleShot shot;
  uint32_t now = 100000;
  float w = 0, timer = NAN;
  bool armed = true;
  int started = 0, ended = 0, dropped = 0;
  float grams = 0, seconds = 0;
  Rig() { hold(5); }
  void tick() {
    const auto e = shot.update(w, timer, armed, now += 250);
    started += e == ScaleShot::STARTED;
    ended += e == ScaleShot::ENDED;
    dropped += e == ScaleShot::DROPPED;
    if (e == ScaleShot::ENDED) { grams = shot.grams(); seconds = shot.seconds(now); }
  }
  void hold(float s) { for (int i = 0; i < s * 4; i++) tick(); }
  void pour(float g, float s) { for (int i = 0; i < s * 4; i++) { w += g / s / 4; tick(); } }
  bool got(float g, float s) {
    return ended == 1 && dropped == 0 && std::fabs(grams - g) < 1 && std::fabs(seconds - s) < 3;
  }
};

int main() {
  { Rig r; r.pour(36, 30); r.hold(20); CHECK(r.got(36, 30)); }
  { Rig r; r.pour(36, 30); r.w = -150; r.hold(3); CHECK(r.got(36, 30)); }                    // cup lifted
  { Rig r; r.pour(36, 30); r.w = 0.4f; r.tick(); r.w = -150; r.hold(3); CHECK(r.got(36, 30)); }  // passing zero
  { Rig r; r.pour(3, 4); r.hold(8); r.pour(33, 25); r.hold(20); CHECK(r.got(36, 37)); }      // pump off for 8 s
  { Rig r; r.pour(30, 25); r.pour(4, 14); r.hold(20); CHECK(r.got(34, 25)); }                // drips aren't shot time
  { Rig r; r.pour(10, 10); r.w = 0; r.hold(1); r.pour(25, 20); r.hold(20); CHECK(r.got(35, 31)); }  // tared midway
  { Rig r; r.w = 160; r.hold(5); r.pour(36, 30); r.hold(20); CHECK(r.got(36, 30)); }         // cup not tared
  { Rig r; r.pour(12, 10); r.w += 80; r.hold(1); r.w -= 80; r.pour(24, 20); r.hold(20); CHECK(r.got(36, 31)); }  // pressed
  { Rig r; r.timer = 0.2f; r.hold(12); r.pour(36, 30); r.hold(20); CHECK(r.got(36, 42)); }   // timer started with the pump
  { Rig r; r.pour(20, 15); r.w = NAN; r.hold(4); CHECK(r.got(20, 15)); }                     // scale lost
  { Rig r; r.pour(125, 27); r.hold(20); CHECK(r.started == 1 && r.dropped == 1); }           // rinse
  { Rig r; r.pour(2, 3); r.hold(20); CHECK(r.dropped == 1 && r.ended == 0); }                // drips
  { Rig r; r.timer = 0.2f; r.hold(40); CHECK(r.dropped == 1); }                              // timer alone
  { Rig r; r.w = 200; r.hold(30); r.w = 0; r.hold(30); CHECK(r.started == 0); }              // cup on and off
  { Rig r; r.armed = false; r.pour(36, 30); r.hold(20); CHECK(r.started == 0); }             // not in Brew
  { Rig r; r.w = NAN; r.hold(60); CHECK(r.started == 0); }                                   // no scale
  { Rig r; r.pour(36, 30); r.hold(20); r.w = 0; r.hold(10); r.pour(30, 25); r.hold(20); CHECK(r.ended == 2); }
  {                                                                                          // its limits are settings
    Rig r; r.shot = ScaleShot({15, 8, 8, 5}); r.hold(5); r.pour(125, 27); r.hold(20); CHECK(r.ended == 1);
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
