// ODRYSS - per-site zoom helpers (pure, platform-neutral).
//
// Zoom is stored as a percentage (100 = default). CEF/Chromium works in
// "zoom levels" where level 0 = 100% and each level multiplies by 1.2, so the
// conversions below are the standard Chromium formulas.
#ifndef ODRYSS_NAVIGATION_ZOOM_UTILS_H_
#define ODRYSS_NAVIGATION_ZOOM_UTILS_H_

#include <string>

namespace odr {

constexpr int kZoomDefaultPercent = 100;
constexpr int kZoomMinPercent = 25;
constexpr int kZoomMaxPercent = 500;

/// Clamps |percent| into [25, 500]; values <= 0 mean "default" (100).
int ClampZoomPercent(int percent);

/// Chromium zoom level for a percentage: ln(percent / 100) / ln(1.2).
double ZoomLevelFromPercent(int percent);

/// Nearest percentage for a Chromium zoom level, clamped to 25..500.
/// Non-finite input yields 100.
int ZoomPercentFromLevel(double level);

/// Next (+1) or previous (-1) zoom preset step (Chromium's levels:
/// 25, 33, 50, 67, 75, 80, 90, 100, 110, 125, 150, 170, 200, 250, 300, 400,
/// 500). Direction 0 returns the clamped current value.
int NextZoomPercent(int current_percent, int direction);

/// Settings key under which a host's zoom percentage is persisted:
/// "zoom.<lowercase host>".
std::string ZoomSettingsKey(const std::string& host);

}  // namespace odr

#endif  // ODRYSS_NAVIGATION_ZOOM_UTILS_H_
