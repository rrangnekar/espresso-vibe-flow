// Host test for the recipe parser, the step runner, the recommendation and the pump-curve pressure estimate:
//   g++ -std=c++17 -o /tmp/pt tests/parser_test.cpp && /tmp/pt
#include "../components/shot_profiles/profile_runner.h"
#include "../pump_curve.h"
#include "../components/shot_profiles/profile_recommend.h"
#include <cmath>
#include <cstdio>
using namespace esphome::shot_profiles;

static int fails = 0;
#define CHECK(c)                                                  \
  do {                                                            \
    if (!(c)) {                                                   \
      printf("FAIL line %d: %s\n", __LINE__, #c);                 \
      fails++;                                                    \
    }                                                             \
  } while (0)

static std::vector<Step> ok(const char *s) {
  std::vector<Step> v;
  std::string e;
  bool r = ProfileParser::parse(s, v, e);
  if (!r)
    printf("FAIL: '%s' -> %s\n", s, e.c_str()), fails++;
  return v;
}
static std::string err(const char *s) {
  std::vector<Step> v;
  std::string e;
  if (ProfileParser::parse(s, v, e))
    printf("FAIL: '%s' should not parse\n", s), fails++;
  return e;
}
static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

// Run a profile in 20 ms ticks; weight/flow come from callbacks. Returns step index at t_end.
template<typename W, typename F> static ProfileRunner run(const std::vector<Step> &p, float t_end, W w, F f) {
  ProfileRunner r;
  r.start(p);
  for (float t = 0; t <= t_end + 1e-4f; t += 0.02f)
    r.update(t, w(t), f(t));
  return r;
}
static float nan_(float) { return NAN; }

int main() {
  // --- Parser ---
  auto a = ok("Soak 4s 25; Ramp-up 3s 25-100; Extraction 10s 100; Cool off 8s 100-60");
  CHECK(a.size() == 4 && a[3].name == "Cool off" && near(a[3].start, 100) && near(a[3].end, 60));
  auto b = ok("4 30; 1500ms 30%-100%;");
  CHECK(b.size() == 2 && b[0].name == "Step 1" && near(b[1].seconds, 1.5f));
  auto c = ok("Low-flow soak 8s 10 until 3g max 20s; Ramp-up 3s 10-100; Extraction 1s 100");
  CHECK(c[0].until == UNTIL_WEIGHT && near(c[0].value, 3) && near(c[0].cap(), 20) && c[0].name == "Low-flow soak");
  auto d = ok("A 5s 50 max 9s until +4g; B 6s 100 UNTIL 1.5G/S; C 3s 80 until <1g/s max 6s; D 1s 70");
  CHECK(d[0].until == UNTIL_WEIGHT_REL && near(d[0].cap(), 9));
  CHECK(d[1].until == UNTIL_FLOW_ABOVE && near(d[1].value, 1.5f) && near(d[1].cap(), 6));
  CHECK(d[2].until == UNTIL_FLOW_BELOW && ProfileParser::until_str(d[2]) == "<1g/s");
  CHECK(ProfileParser::until_str(d[0]) == "+4g" && ProfileParser::until_str(d[1]) == "1.5g/s");
  CHECK(err("Bad 4x 25").find("bad duration") != std::string::npos);
  CHECK(err("Too strong 4s 120").find("bad power") != std::string::npos);
  CHECK(err("JustOne").find("need") != std::string::npos);
  CHECK(err("   ;  ") == "empty");
  CHECK(err("A 4s 25 until 3g").find("last step") != std::string::npos);
  CHECK(err("A 4s 25 max 9s; B 1s 100").find("max needs") != std::string::npos);
  CHECK(err("A 4s 25 until 3g max 2s; B 1s 100").find("shorter") != std::string::npos);
  CHECK(err("A 4s 25 until 3x; B 1s 100").find("bad trigger") != std::string::npos);
  CHECK(err("A 4s 25 until <3g; B 1s 100").find("bad trigger") != std::string::npos);
  CHECK(err("A 4s 25 until +1g/s; B 1s 100").find("bad trigger") != std::string::npos);
  // The last step may leave out its time; no other step may, and a ramp may not.
  auto u = ok("Full power 100");
  CHECK(u.size() == 1 && u[0].name == "Full power" && near(u[0].seconds, 0) && near(u[0].end, 100));
  auto u2 = ok("Ramp-up 3s 30-100; Extraction 100");
  CHECK(u2[1].name == "Extraction" && near(u2[1].seconds, 0));
  CHECK(ok("100")[0].name == "Step 1");
  CHECK(err("Soak 25; Hold 10s 100").find("needs a time") != std::string::npos);
  CHECK(err("Decline 100-40").find("ramp needs a time") != std::string::npos);
  CHECK(err("Soak 4s 25; Hold 4x 100").find("bad duration") != std::string::npos);
  {
    ProfileRunner r;
    r.start(u2);
    CHECK(near(r.update(1.5f, NAN, NAN), 65) && near(r.update(9, NAN, NAN), 100) && r.step_index() == 1);
  }

  // --- Runner: timed (no scale) ---
  auto p = ok("Soak 8s 10 until 3g max 20s; Ramp 4s 20-100; Hold 1s 100");
  {
    ProfileRunner r;
    r.start(p);
    CHECK(near(r.update(0, NAN, NAN), 10));
    CHECK(near(r.update(7.9f, NAN, NAN), 10) && r.step_index() == 0);
    CHECK(near(r.update(8.0f, NAN, NAN), 20) && r.step_index() == 1);  // trigger step falls back to 8 s
    CHECK(near(r.update(10.0f, NAN, NAN), 60));                       // mid-ramp
    CHECK(near(r.update(100.0f, NAN, NAN), 100) && r.step_index() == 2);  // last step holds
    CHECK(r.notes() == "no scale");
  }
  // --- Runner: weight trigger fires at 3 g (weight rises 0.5 g/s from t=0) ---
  {
    auto r = run(p, 6.5f, [](float t) { return 0.5f * t; }, nan_);
    CHECK(r.step_index() == 1);
    CHECK(r.notes().find("Soak 3.0g 6.0s") == 0);
  }
  // --- Weight already in the cup at handover: step skipped ---
  {
    auto r = run(p, 0.05f, [](float) { return 5.2f; }, nan_);
    CHECK(r.step_index() == 1 && r.notes().find("skipped 5.2g") != std::string::npos);
  }
  // --- No weight rise (no cup): waits until max, not the 8 s duration ---
  {
    auto r = run(p, 19.9f, [](float) { return 0.0f; }, nan_);
    CHECK(r.step_index() == 0);
    auto r2 = run(p, 20.05f, [](float) { return 0.0f; }, nan_);
    CHECK(r2.step_index() == 1 && r2.notes().find("max 20s") != std::string::npos);
  }
  // --- Scale drops out mid-step after the duration: moves on at once ---
  {
    auto r = run(p, 10.0f, [](float t) { return t < 9.0f ? 0.0f : NAN; }, nan_);
    CHECK(r.step_index() == 1);
  }
  // --- Relative weight ---
  {
    auto q = ok("Hold 5s 100 until +4g max 30s; End 1s 50");
    auto r = run(q, 3.9f, [](float t) { return 10.0f + t; }, nan_);  // starts at 10 g, +1 g/s
    CHECK(r.step_index() == 0);
    auto r2 = run(q, 4.1f, [](float t) { return 10.0f + t; }, nan_);
    CHECK(r2.step_index() == 1);
  }
  // --- Flow above: already flowing at step start must wait 1 s settle + 0.5 s hold ---
  {
    auto q = ok("Peak 5s 100 until 1.5g/s max 12s; Decline 15s 100-45");
    auto two = [](float) { return 2.0f; };
    auto w = [](float) { return 10.0f; };
    CHECK(run(q, 1.4f, w, two).step_index() == 0);
    CHECK(run(q, 1.6f, w, two).step_index() == 1);
    // A 0.3 s spike doesn't count
    auto spike = [](float t) { return (t > 3.0f && t < 3.3f) ? 3.0f : 0.5f; };
    CHECK(run(q, 11.9f, w, spike).step_index() == 0);
    // Flow without weight (scale gone) = timed
    CHECK(run(q, 5.05f, nan_, two).step_index() == 1);
  }
  // --- Flow below ---
  {
    auto q = ok("Push 2s 100 until <1g/s max 10s; Rest 1s 40");
    auto f = [](float t) { return t < 4.0f ? 2.0f : 0.8f; };
    auto w = [](float) { return 10.0f; };
    CHECK(run(q, 4.4f, w, f).step_index() == 0);
    CHECK(run(q, 4.6f, w, f).step_index() == 1);
  }
  // --- Several skips in one tick ---
  {
    auto q = ok("A 5s 10 until 2g; B 5s 20 until 3g; C 1s 90");
    ProfileRunner r;
    r.start(q);
    CHECK(near(r.update(0, 4.0f, NAN), 90) && r.step_index() == 2);
  }
  // --- Empty profile ---
  {
    ProfileRunner r;
    r.start({});
    CHECK(near(r.update(1, NAN, NAN), 100));
  }

  // --- Pressure from flow (Ulka EP5FM curve) ---
  {
    const char *ep5 = "0:510,2:435,4:365,6:295,8:225,10:150,12:50,13.3:0";
    using evf::pressure_from_flow;
    CHECK(near(pressure_from_flow(ep5, 800), 0));     // above the curve
    CHECK(near(pressure_from_flow(ep5, 510), 0));
    CHECK(near(pressure_from_flow(ep5, 225), 8));
    CHECK(near(pressure_from_flow(ep5, 187.5f), 9));  // halfway 8..10
    CHECK(near(pressure_from_flow(ep5, 114), 10.72f));
    CHECK(near(pressure_from_flow(ep5, 0), 13.3f));
    CHECK(near(pressure_from_flow(ep5, -5), 13.3f));  // below the curve
    CHECK(std::isnan(pressure_from_flow("", 100)));
    CHECK(std::isnan(pressure_from_flow("0:510,x", 100)));
    evf::PressureEstimator any(ep5, 2, 30, 1), flowing(ep5, 2, 30, 1, 0.5f);
    CHECK(near(any.update(3, 1, 0.2f, 5, 10), 12.99f) && std::isnan(flowing.update(3, 1, 0.2f, 5, 10)));
    CHECK(near(flowing.update(3, 1, 1.9f, 5, 10), 10.72f));
  }

  // Recommendation: roast and ratio from a recipe's shape (same rules as the standalone recommender).
  {
    struct { const char *recipe, *want; } rc[] = {
        {"Full power 100", "medium-dark 1:2 18g/36g"},
        {"Ramp-up 3s 40-100; Peak 4s 100 until 2g/s max 6s; Decline 15s 100-45", "medium-dark 1:2.5 18g/45g"},
        {"Extra pre-infusion 5s 30 until +2g max 12s; Ramp-up 3s 30-100; Extraction 100", "medium 1:2 18g/36g"},
        {"Pre-infusion 8s 25 until +2g max 15s; Rise 3s 25-100; Hold 4s 100 until 2g/s max 6s; Decline 20s 100-40",
         "medium 1:2.5 18g/45g"},
        {"Low-flow soak 8s 15 until +3g max 20s; Ramp-up 3s 15-100; Extraction 100", "medium-light to light 1:2 18g/36g"},
        {"Saturate 8s 15 until +3g max 20s; Rise 3s 15-100; Extraction 25s 100-50", "medium-light to light 1:2.5 18g/45g"},
        {"Ramp-up 2s 40-60; Turbo flow 60", "light 1:3.5 18g/63g"},
        {"Bloom 6s 0; Ramp-up 4s 45-100; Extraction 6s 100 until 2g/s max 10s; Taper 10s 100-65", "light 1:3 18g/54g"},
        {"Drip 6s 0; Pressurize 6s 30-100; Peak 3s 100 until 2g/s max 8s; Extraction 20s 85-60", "light 1:3 18g/54g"},
    };
    for (auto &c : rc) {
      const std::string got = ProfileRecommend::text(ok(c.recipe), 18);
      if (got != c.want)
        printf("FAIL recommend '%s'\n  got %s, want %s\n", c.recipe, got.c_str(), c.want), fails++;
    }
    CHECK(ProfileRecommend::text({}, 18) == "");
    CHECK(ProfileRecommend::text(ok("Ramp-up 2s 40-60; Turbo flow 60"), 15) == "light 1:3.5 15g/52.5g");
  }

  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails ? 1 : 0;
}
