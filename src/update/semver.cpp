// ODRYSS - Semantic version parsing/comparison. See semver.h.
#include "update/semver.h"

#include <cctype>
#include <cstdlib>

namespace odr {
namespace update {

namespace {

bool AllDigits(const std::string& s) {
  if (s.empty()) return false;
  for (char c : s) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}

// One prerelease identifier comparison per semver 2.0.0 rule 11.
int CompareIdentifier(const std::string& a, const std::string& b) {
  bool a_num = AllDigits(a);
  bool b_num = AllDigits(b);
  if (a_num && b_num) {
    // Numeric identifiers never have leading zeros in valid semver; a
    // plain numeric compare is still used so "01" == "1" does not crash.
    long long av = std::strtoll(a.c_str(), nullptr, 10);
    long long bv = std::strtoll(b.c_str(), nullptr, 10);
    if (av < bv) return -1;
    if (av > bv) return 1;
    return 0;
  }
  if (a_num) return -1;  // numeric identifiers sort lower than alphanumeric
  if (b_num) return 1;
  if (a < b) return -1;
  if (a > b) return 1;
  return 0;
}

int ComparePrerelease(const std::string& a, const std::string& b) {
  // A version with a prerelease has lower precedence than the same
  // version without (rule 10).
  if (a.empty() && b.empty()) return 0;
  if (a.empty()) return 1;
  if (b.empty()) return -1;

  size_t ai = 0, bi = 0;
  while (ai <= a.size() && bi <= b.size()) {
    size_t a_next = a.find('.', ai);
    size_t b_next = b.find('.', bi);
    if (a_next == std::string::npos) a_next = a.size();
    if (b_next == std::string::npos) b_next = b.size();
    std::string a_id = a.substr(ai, a_next - ai);
    std::string b_id = b.substr(bi, b_next - bi);
    int cmp = CompareIdentifier(a_id, b_id);
    if (cmp != 0) return cmp;
    if (a_next == a.size() && b_next == b.size()) return 0;
    ai = (a_next == a.size()) ? a.size() + 1 : a_next + 1;
    bi = (b_next == b.size()) ? b.size() + 1 : b_next + 1;
    if (ai > a.size() && bi > b.size()) return 0;
    if (ai > a.size()) return -1;  // fewer identifiers = lower precedence
    if (bi > b.size()) return 1;
  }
  return 0;
}

}  // namespace

bool SemVer::Parse(const std::string& text, SemVer* out) {
  if (!out) return false;
  std::string s = text;
  // Trim whitespace.
  size_t b = s.find_first_not_of(" \t\r\n");
  size_t e = s.find_last_not_of(" \t\r\n");
  if (b == std::string::npos) return false;
  s = s.substr(b, e - b + 1);
  if (s.size() > 1 && (s[0] == 'v' || s[0] == 'V')) s = s.substr(1);
  if (s.empty()) return false;

  // Split prerelease.
  std::string core = s;
  std::string pre;
  size_t dash = s.find('-');
  if (dash != std::string::npos) {
    core = s.substr(0, dash);
    pre = s.substr(dash + 1);
    if (pre.empty()) return false;
    for (char c : pre) {
      if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' &&
          c != '-') {
        return false;
      }
    }
  }
  if (core.find('+') != std::string::npos) {
    // Build metadata is accepted but ignored for precedence.
    core = core.substr(0, core.find('+'));
  }

  // core must be exactly three dot-separated numeric parts.
  size_t d1 = core.find('.');
  if (d1 == std::string::npos) return false;
  size_t d2 = core.find('.', d1 + 1);
  if (d2 == std::string::npos) return false;
  if (core.find('.', d2 + 1) != std::string::npos) return false;
  std::string ma = core.substr(0, d1);
  std::string mi = core.substr(d1 + 1, d2 - d1 - 1);
  std::string pa = core.substr(d2 + 1);
  if (!AllDigits(ma) || !AllDigits(mi) || !AllDigits(pa)) return false;
  if (ma.size() > 9 || mi.size() > 9 || pa.size() > 9) return false;

  out->major = std::atoi(ma.c_str());
  out->minor = std::atoi(mi.c_str());
  out->patch = std::atoi(pa.c_str());
  out->prerelease = pre;
  return true;
}

int SemVer::Compare(const SemVer& a, const SemVer& b) {
  if (a.major != b.major) return a.major < b.major ? -1 : 1;
  if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
  if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
  return ComparePrerelease(a.prerelease, b.prerelease);
}

std::string SemVer::ToString() const {
  std::string s = std::to_string(major) + "." + std::to_string(minor) + "." +
                  std::to_string(patch);
  if (!prerelease.empty()) s += "-" + prerelease;
  return s;
}

}  // namespace update
}  // namespace odr
