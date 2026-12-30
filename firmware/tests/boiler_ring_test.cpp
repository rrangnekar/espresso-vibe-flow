// Host test for boiler_ring.h: g++ -std=c++17 -o /tmp/br firmware/tests/boiler_ring_test.cpp && /tmp/br
#include <cstdio>
#include "../components/boiler_log/boiler_ring.h"
using esphome::boiler_log::BoilerRing;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main() {
  BoilerRing r;
  float t = 0, p = 0;
  CHECK(!r.ago(0, t, p));
  for (int i = 0; i < 20; i++) r.add(i, 93, i);
  CHECK(r.ago(0, t, p) && t == 19 && p == 19);
  CHECK(r.ago(15, t, p) && t == 4);
  CHECK(!r.ago(20, t, p));
  for (int i = 20; i < 1500; i++) r.add(i * 0.1f, NAN, i % 101);  // wraps
  CHECK(r.count == BoilerRing::SIZE && r.head == 1500 % 600);
  CHECK(r.ago(0, t, p) && std::fabs(t - 149.9f) < 0.01f && p == 1499 % 101);
  CHECK(r.ago(599, t, p) && std::fabs(t - 90.0f) < 0.01f);
  CHECK(!r.ago(600, t, p));
  r.add(NAN, NAN, NAN);
  CHECK(r.ago(0, t, p) && std::isnan(t) && std::isnan(p));
  r.add(-5, NAN, 100);
  CHECK(r.ago(0, t, p) && t == 0 && p == 100);
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails != 0;
}
