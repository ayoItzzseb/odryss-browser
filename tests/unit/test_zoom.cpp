// ODRYSS - Unit tests for per-site zoom helpers (zoom_utils).
#include "tests/unit/test_main.h"

#include <cmath>

#include "navigation/zoom_utils.h"

namespace odr {
namespace {

ODR_TEST(ZoomPercentLevelRoundTrip) {
  ODR_EXPECT(std::fabs(ZoomLevelFromPercent(100)) < 1e-9);
  ODR_EXPECT(ZoomLevelFromPercent(120) > 0.99 && ZoomLevelFromPercent(120) < 1.01);
  ODR_EXPECT(ZoomLevelFromPercent(50) < -3.7 && ZoomLevelFromPercent(50) > -3.9);
  // Level -> percent recovers the standard presets (within rounding).
  const int presets[] = {50, 75, 90, 110, 125, 150, 200, 300};
  for (int p : presets) {
    int back = ZoomPercentFromLevel(ZoomLevelFromPercent(p));
    ODR_EXPECT(std::abs(back - p) <= 1);
  }
  ODR_EXPECT(ZoomPercentFromLevel(0.0) == 100);
  ODR_EXPECT(ZoomPercentFromLevel(-1000.0) == 25);
  ODR_EXPECT(ZoomPercentFromLevel(1000.0) == 500);
  ODR_EXPECT(ZoomPercentFromLevel(std::nan("")) == 100);
}

ODR_TEST(ZoomClampAndPresets) {
  ODR_EXPECT(ClampZoomPercent(0) == 100);
  ODR_EXPECT(ClampZoomPercent(-50) == 100);
  ODR_EXPECT(ClampZoomPercent(1) == 25);
  ODR_EXPECT(ClampZoomPercent(1000) == 500);
  ODR_EXPECT(ClampZoomPercent(125) == 125);

  ODR_EXPECT(NextZoomPercent(100, 1) == 110);
  ODR_EXPECT(NextZoomPercent(100, -1) == 90);
  ODR_EXPECT(NextZoomPercent(90, 1) == 100);
  ODR_EXPECT(NextZoomPercent(110, -1) == 100);
  ODR_EXPECT(NextZoomPercent(500, 1) == 500);
  ODR_EXPECT(NextZoomPercent(25, -1) == 25);
  ODR_EXPECT(NextZoomPercent(500, -1) == 400);
  ODR_EXPECT(NextZoomPercent(25, 1) == 33);
  ODR_EXPECT(NextZoomPercent(115, 1) == 125);   // off-preset value
  ODR_EXPECT(NextZoomPercent(115, -1) == 110);
  ODR_EXPECT(NextZoomPercent(150, 0) == 150);
}

ODR_TEST(ZoomSettingsKeyPerHost) {
  ODR_EXPECT(ZoomSettingsKey("Example.COM") == "zoom.example.com");
  ODR_EXPECT(ZoomSettingsKey("docs.example.org") == "zoom.docs.example.org");
}

}  // namespace
}  // namespace odr
