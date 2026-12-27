// Host test for the display's last cup weight:
//   g++ -std=c++17 -o /tmp/wh tests/weight_hold_test.cpp && /tmp/wh
#include <cstdio>
#include "../weight_hold.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

struct Rig {
  evf::WeightHold h;
  uint32_t t = 1000;
  float shown = NAN;
  void put(float w, float seconds = 0.25f) {
    for (float s = 0; s < seconds; s += 0.25f, t += 250) shown = h.update(w, t, 30000);
  }
  void pour(float to) { for (float w = 0; w <= to; w += 1) put(w); }
  bool none() const { return std::isnan(shown); }
};

// A recorded shot: cup on (261 g), tared, 100.5 g of water, then the scale jumped to 0.
static const float SHOT[] = {
    20.7f, 261.1f, 0, 0.9f, 3.7f, 4.9f, 6.3f, 7.7f, 8.7f, 10.1f, 11.4f, 12.4f, 13.7f, 15,
    16.3f, 17.4f, 18.7f, 19.7f, 20.9f, 21.8f, 23.6f, 24.5f, 25.7f, 26.7f, 28, 29.4f, 30.3f, 31.8f,
    32.6f, 34, 34.9f, 36.1f, 37.1f, 38.8f, 39.7f, 41.6f, 42.5f, 43.9f, 45.4f, 46.2f, 47.6f, 48.4f,
    49.7f, 50.7f, 52, 53.3f, 54.5f, 55.4f, 56.7f, 57.6f, 59, 59.8f, 61.2f, 62.1f, 63.5f, 64.3f,
    65.8f, 66.8f, 68.7f, 70.1f, 71.1f, 72.5f, 73.5f, 74.9f, 75.7f, 77.2f, 78.1f, 79.6f, 80.5f, 81.9f,
    83.3f, 84.8f, 86.2f, 87.6f, 88.6f, 90, 91, 92.4f, 93.4f, 94.8f, 95.7f, 97.1f, 98.5f, 100.1f,
    100.5f, 100.4f, 100.5f, 0};

int main() {
  { Rig r; bool early = false; float last = NAN;
    for (float w : SHOT) { r.put(w); if (w >= 1) early |= !r.none(); if (!r.none()) last = r.shown; }
    CHECK(!early);
    CHECK(std::fabs(last - 100.5f) < 0.01f); }
  { Rig r; r.put(0, 2); r.put(261, 5); r.put(0, 1); CHECK(r.none()); }                          // empty cup tared
  { Rig r; r.pour(36); r.put(-160, 1); CHECK(r.shown == 36); r.put(-160, 30); CHECK(r.none()); }  // cup lifted
  { Rig r; r.pour(36); r.put(48); r.put(-160); CHECK(r.shown == 36); }                          // pressed while lifting
  { Rig r; r.pour(36); r.put(0, 1); CHECK(r.shown == 36); r.pour(3); CHECK(r.none()); }         // next shot starts
  { Rig r; r.pour(36); r.put(0, 1); r.put(NAN); CHECK(r.none()); }                              // scale off
  { Rig r; r.pour(3); r.put(-160); CHECK(r.none()); }                                           // only a few drips
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
