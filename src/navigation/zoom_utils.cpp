// ODRYSS - per-site zoom helpers. See zoom_utils.h.
#include "navigation/zoom_utils.h"

#include <cmath>

#include "util/strings.h"

namespace odr {

namespace {

// Chromium's kZoomFactors presets, expressed as percentages.
constexpr int kPresets[] = {25,  33,  50,  67,  75,  80,  90,  100,
                            110, 125, 150, 170, 200, 250, 300, 400, 500};
constexpr int kPresetCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));

}  // namespace

int ClampZoomPercent(int percent) {
  if (percent <= 0) return kZoomDefaultPercent;
  if (percent < kZoomMinPercent) return kZoomMinPercent;
  if (percent > kZoomMaxPercent) return kZoomMaxPercent;
  return percent;
}

double ZoomLevelFromPercent(int percent) {
  int clamped = ClampZoomPercent(percent);
  return std::log(static_cast<double>(clamped) / 100.0) / std::log(1.2);
}

int ZoomPercentFromLevel(double level) {
  if (!(level == level)) return kZoomDefaultPercent;  // NaN
  double factor = std::pow(1.2, level);
  double percent = factor * 100.0;
  if (percent < kZoomMinPercent) return kZoomMinPercent;
  if (percent > kZoomMaxPercent) return kZoomMaxPercent;
  return static_cast<int>(std::lround(percent));
}

int NextZoomPercent(int current_percent, int direction) {
  int current = ClampZoomPercent(current_percent);
  if (direction > 0) {
    for (int i = 0; i < kPresetCount; ++i) {
      if (kPresets[i] > current) return kPresets[i];
    }
    return kZoomMaxPercent;
  }
  if (direction < 0) {
    for (int i = kPresetCount - 1; i >= 0; --i) {
      if (kPresets[i] < current) return kPresets[i];
    }
    return kZoomMinPercent;
  }
  return current;
}

std::string ZoomSettingsKey(const std::string& host) {
  return "zoom." + AsciiLower(host);
}

}  // namespace odr
