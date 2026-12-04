#pragma once
// Plain C++ (no ESPHome deps) so it can be unit-tested on a PC.
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace esphome {
namespace shot_profiles {

// What can end a step early (needs the scale). Same numbers as select.py.
enum Until : uint8_t {
  UNTIL_NONE = 0,
  UNTIL_WEIGHT = 1,      // cup weight since the button press >= value g     ("4g")
  UNTIL_WEIGHT_REL = 2,  // cup weight gained during this step >= value g    ("+4g")
  UNTIL_FLOW_ABOVE = 3,  // scale flow >= value g/s                          ("1.5g/s")
  UNTIL_FLOW_BELOW = 4,  // scale flow <= value g/s                          ("<1g/s")
};

struct Step {
  std::string name;
  float seconds;  // ramp time; also the step's length when it has no trigger or there is no scale
  float start;    // pump power at step start (% of full, 0 = pause)
  float end;      // pump power at step end (% of full)
  uint8_t until{UNTIL_NONE};
  float value{0};
  float max_s{0};  // with a trigger and a scale: end the step after this at the latest (0 = seconds)

  float cap() const { return this->max_s > this->seconds ? this->max_s : this->seconds; }
};

// ---------------------------------------------------------------------------
// Profile recipe format (one per profile, max 255 chars):
//
//   <name> <duration> <power> [until <trigger>] [max <duration>]; ...
//
//   name      optional, may contain spaces ("Cool off"). Default "Step N".
//   duration  4s | 1500ms | 0.5s | 4   (bare number = seconds). The last step may leave it out
//             ("Extraction 100"), since it holds until the shot stops; a ramp still needs it.
//   power     25 | 25%                 constant
//             25-100 | 25%-100%        linear ramp over <duration>, then held
//   trigger   4g      cup weight since the button press reaches 4 g
//                     (already there when the step starts = the step is skipped)
//             +4g     4 g more in the cup since this step started
//             1.5g/s  scale flow rises to 1.5 g/s     } checked after the first 1 s of the
//             <1g/s   scale flow falls to 1 g/s       } step, must hold for 0.5 s
//   max       with a trigger: the longest the step may run while waiting for it (default:
//             <duration>). Without a scale, a step with a trigger simply runs <duration>.
//
//   The last step can't have a trigger: it runs until the shot is stopped (never automatic).
//
//   Example:  Soak 8s 15 until 3g max 20s; Ramp-up 3s 15-100; Extraction 10s 100; Cool off 8s 100-60
// ---------------------------------------------------------------------------
class ProfileParser {
 public:
  // Returns true on success. On failure `error` describes the problem.
  static bool parse(const std::string &src, std::vector<Step> &out, std::string &error) {
    out.clear();
    size_t pos = 0;
    int n = 0;
    while (pos <= src.size()) {
      size_t semi = src.find(';', pos);
      if (semi == std::string::npos)
        semi = src.size();
      std::string seg = trim_(src.substr(pos, semi - pos));
      pos = semi + 1;
      if (seg.empty())
        continue;
      n++;
      const std::string where = "step " + std::to_string(n);
      std::vector<std::string> tok = split_ws_(seg);
      Step st;
      // Optional trailing "until <trigger>" and "max <duration>", in either order.
      bool has_until = false, has_max = false;
      while (tok.size() >= 4) {
        const std::string kw = lower_(tok[tok.size() - 2]);
        if (kw == "until" && !has_until) {
          if (!parse_until_(tok.back(), st.until, st.value)) {
            error = where + ": bad trigger '" + tok.back() + "' (use 4g, +4g, 1.5g/s or <1g/s)";
            return false;
          }
          has_until = true;
        } else if (kw == "max" && !has_max) {
          if (!parse_duration_(tok.back(), st.max_s)) {
            error = where + ": bad max '" + tok.back() + "' (use 20s)";
            return false;
          }
          has_max = true;
        } else {
          break;
        }
        tok.resize(tok.size() - 2);
      }
      if (tok.empty()) {
        error = where + " ('" + seg + "'): need <duration> <power>";
        return false;
      }
      if (!parse_power_(tok.back(), st.start, st.end)) {
        error = tok.size() < 2 ? where + " ('" + seg + "'): need <duration> <power>"
                               : where + ": bad power '" + tok.back() + "' (use 0-100 or 25-100)";
        return false;
      }
      // The time may be left out (only the last step may do that, checked below). A word that
      // starts like a number is a time, so a typo there is an error rather than part of the name.
      bool timed = false;
      if (tok.size() >= 2) {
        const std::string &d = tok[tok.size() - 2];
        timed = parse_duration_(d, st.seconds);
        if (!timed && (std::isdigit((unsigned char) d[0]) || d[0] == '.')) {
          error = where + ": bad duration '" + d + "' (use 4s, 1500ms)";
          return false;
        }
      }
      if (!timed)
        st.seconds = -1;
      if (has_max && !has_until) {
        error = where + ": max needs a trigger (until ...)";
        return false;
      }
      if (has_max && st.max_s < st.seconds) {
        error = where + ": max is shorter than the step";
        return false;
      }
      std::string name;
      for (size_t i = 0; i + (timed ? 2 : 1) < tok.size(); i++) {
        if (!name.empty())
          name += ' ';
        name += tok[i];
      }
      st.name = name.empty() ? "Step " + std::to_string(n) : name;
      out.push_back(st);
    }
    if (out.empty()) {
      error = "empty";
      return false;
    }
    if (out.back().until != UNTIL_NONE) {
      error = "the last step can't have a trigger: it runs until you stop the shot";
      return false;
    }
    for (size_t i = 0; i < out.size(); i++) {
      if (out[i].seconds >= 0)
        continue;
      if (i + 1 < out.size()) {
        error = "step " + std::to_string(i + 1) + ": needs a time (only the last step can leave it out)";
        return false;
      }
      if (out[i].start != out[i].end) {
        error = "step " + std::to_string(i + 1) + ": a ramp needs a time";
        return false;
      }
      out[i].seconds = 0;  // holds from its start
    }
    return true;
  }

  /// The trigger as written in a recipe ("4g", "+4g", "1.5g/s", "<1g/s"); "" for none.
  static std::string until_str(const Step &s) {
    char v[16];
    snprintf(v, sizeof(v), "%g", s.value);
    switch (s.until) {
      case UNTIL_WEIGHT:
        return std::string(v) + "g";
      case UNTIL_WEIGHT_REL:
        return "+" + std::string(v) + "g";
      case UNTIL_FLOW_ABOVE:
        return std::string(v) + "g/s";
      case UNTIL_FLOW_BELOW:
        return "<" + std::string(v) + "g/s";
      default:
        return "";
    }
  }

 private:
  static std::string trim_(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char) s[a]))
      a++;
    while (b > a && std::isspace((unsigned char) s[b - 1]))
      b--;
    return s.substr(a, b - a);
  }
  static std::string lower_(std::string s) {
    for (auto &c : s)
      c = (char) std::tolower((unsigned char) c);
    return s;
  }
  static std::vector<std::string> split_ws_(const std::string &s) {
    std::vector<std::string> v;
    size_t i = 0;
    while (i < s.size()) {
      while (i < s.size() && std::isspace((unsigned char) s[i]))
        i++;
      size_t j = i;
      while (j < s.size() && !std::isspace((unsigned char) s[j]))
        j++;
      if (j > i)
        v.push_back(s.substr(i, j - i));
      i = j;
    }
    return v;
  }
  static bool parse_number_(const std::string &s, float &v) {
    if (s.empty() || !(std::isdigit((unsigned char) s[0]) || s[0] == '.'))
      return false;
    char *end = nullptr;
    v = strtof(s.c_str(), &end);
    return end != s.c_str() && *end == '\0' && std::isfinite(v);
  }
  static bool parse_pct_(std::string s, float &v) {
    if (!s.empty() && s.back() == '%')
      s.pop_back();
    return parse_number_(s, v) && v >= 0.0f && v <= 100.0f;
  }
  static bool parse_power_(const std::string &s, float &start, float &end) {
    const size_t dash = s.find('-', 1);  // skip a leading sign position
    if (dash == std::string::npos) {
      if (!parse_pct_(s, start))
        return false;
      end = start;
      return true;
    }
    return parse_pct_(s.substr(0, dash), start) && parse_pct_(s.substr(dash + 1), end);
  }
  static bool parse_duration_(std::string s, float &secs) {
    float mult = 1.0f;
    s = lower_(s);
    if (s.size() > 2 && s.compare(s.size() - 2, 2, "ms") == 0) {
      mult = 0.001f;
      s.resize(s.size() - 2);
    } else if (!s.empty() && s.back() == 's') {
      s.pop_back();
    }
    float v;
    if (!parse_number_(s, v) || v <= 0.0f)
      return false;
    secs = v * mult;
    return secs <= 600.0f;
  }
  static bool parse_until_(std::string s, uint8_t &kind, float &value) {
    s = lower_(s);
    char sign = 0;
    if (!s.empty() && (s[0] == '+' || s[0] == '<' || s[0] == '>')) {
      sign = s[0];
      s.erase(0, 1);
    }
    const bool flow = s.size() > 3 && s.compare(s.size() - 3, 3, "g/s") == 0;
    if (flow)
      s.resize(s.size() - 3);
    else if (!s.empty() && s.back() == 'g')
      s.pop_back();
    else
      return false;
    if (!parse_number_(s, value) || value <= 0.0f)
      return false;
    if (flow) {
      if (sign == '+' || value > 20.0f)
        return false;
      kind = sign == '<' ? UNTIL_FLOW_BELOW : UNTIL_FLOW_ABOVE;
    } else {
      if (sign == '<' || value > 200.0f)
        return false;
      kind = sign == '+' ? UNTIL_WEIGHT_REL : UNTIL_WEIGHT;
    }
    return true;
  }
};

}  // namespace shot_profiles
}  // namespace esphome
