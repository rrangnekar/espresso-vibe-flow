#pragma once
// What coffee a recipe suits, from its shape: soak or pump-off bloom before full power, peak power,
// how far it declines after the peak, how long it runs. Gives a roast level and a shot ratio
// (whole or half), e.g. "medium-dark 1:2 18g/36g". Rules of thumb, information only. Powers are % of full pump power.
// Plain C++ (no ESPHome headers) so tests/parser_test.cpp can check it on the host.

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "profile_parser.h"

namespace esphome {
namespace shot_profiles {

class ProfileRecommend {
 public:
  struct Result {
    std::string roast;  // e.g. "medium" or "medium-light to light"
    float ratio{0};     // 2, 2.5, 3 ...
    float level{0};     // 0 = dark .. 3.4 = ultra-light (for sorting)
  };

  /// False for an empty recipe (nothing to judge).
  static bool judge(const std::vector<Step> &steps, Result &out) {
    if (steps.empty())
      return false;
    float soak = 0, peak = 0, length = 0;
    bool bloom = false, seen_high = false;
    for (const Step &s : steps) {
      const float hi = s.start > s.end ? s.start : s.end;
      if (hi >= 82)
        seen_high = true;
      if (!seen_high && hi <= 41.5f) {
        // a triggered step usually ends between its time and its max; a near-pause soaks more
        const float t = s.seconds, mx = s.until != UNTIL_NONE ? s.cap() : t;
        soak += (t + 0.5f * (mx - t)) * (hi <= 23.5f ? 1.0f : 0.6f);
        bloom = bloom || s.start == 0;
      }
      if (hi > peak)
        peak = hi;
      length += s.seconds;
    }
    size_t ipk = 0;
    while ((steps[ipk].start > steps[ipk].end ? steps[ipk].start : steps[ipk].end) < peak)
      ipk++;
    float finish = steps[ipk].end;  // lowest power after the peak
    for (size_t k = ipk + 1; k < steps.size(); k++) {
      const float lo = steps[k].start < steps[k].end ? steps[k].start : steps[k].end;
      if (lo < finish)
        finish = lo;
    }
    const float decline = peak - finish;

    float level, lo, hi;
    if (peak <= 77.5f) {  // low power all through: turbo-like
      level = 2.8f, lo = 2.8f, hi = 4.2f;
    } else {
      level = 0.6f + std::fmin(2.0f, 0.134f * soak) + (bloom ? 1.4f : 0) - (peak < 95 ? 0.4f : 0);
      lo = 1.7f, hi = 2.5f;
      if (decline >= 27)
        lo += 0.1f, hi += 0.3f;
      if (bloom && decline >= 22.5f)
        lo = 2.2f, hi = 3.3f;
      if (length >= 40)
        hi += 0.3f;
    }
    out.level = level;
    out.ratio = std::round((lo + hi) / 2 * 2) / 2;

    static const char *const NAMES[] = {"dark", "medium-dark", "medium", "medium-light", "light", "ultra-light"};
    static const float LEVELS[] = {0.0f, 0.7f, 1.4f, 2.1f, 2.8f, 3.4f};
    int a = 0;
    for (int k = 1; k < 6; k++)
      if (std::fabs(LEVELS[k] - level) < std::fabs(LEVELS[a] - level))
        a = k;
    int b = -1;  // the next nearest, if the recipe sits between two
    for (int k = 0; k < 6; k++)
      if (k != a && (b < 0 || std::fabs(LEVELS[k] - level) < std::fabs(LEVELS[b] - level)))
        b = k;
    if (std::fabs(LEVELS[b] - level) <= 0.45f)
      out.roast = std::string(NAMES[a < b ? a : b]) + " to " + NAMES[a < b ? b : a];
    else
      out.roast = NAMES[a];
    return true;
  }

  /// "medium-dark 1:2 18g/36g", or "" for an empty recipe.
  static std::string text(const std::vector<Step> &steps, float dose) {
    Result r;
    if (!judge(steps, r))
      return "";
    return r.roast + " 1:" + num_(r.ratio) + " " + num_(dose) + "g/" + num_(dose * r.ratio) + "g";
  }

 protected:
  static std::string num_(float v) {  // at most one decimal, no trailing ".0"
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f", std::round(v * 10) / 10);
    std::string s = buf;
    if (s.size() > 2 && s.compare(s.size() - 2, 2, ".0") == 0)
      s.resize(s.size() - 2);
    return s;
  }
};

}  // namespace shot_profiles
}  // namespace esphome
