// ODRYSS - Tab model.
#ifndef ODRYSS_TABS_TAB_H_
#define ODRYSS_TABS_TAB_H_

#include <cstdint>
#include <memory>
#include <string>

namespace odr {

enum class TabState { kNormal = 0, kLoading = 1, kSleeping = 2, kClosing = 3 };

/// A single tab. Browser objects are owned by CEF; the tab only references
/// them and keeps display metadata. A sleeping tab has no browser at all.
struct Tab {
  int64_t id = 0;
  int64_t window_slot = 0;   // Session restore slot.
  std::string url;
  std::string title;
  std::string favicon_url;
  std::string favicon_path;
  bool pinned = false;
  bool is_private = false;
  bool audio_playing = false;
  bool loading = false;
  int load_progress = 0;     // -1 unknown, else 0..100.
  bool can_go_back = false;
  bool can_go_forward = false;
  bool ever_loaded = false;
  bool excluded_from_sleep = false;  // Manual per-tab exclusion.
  int64_t updated_ms_hint = 0;       // Last activity hint (sleep policy).
  TabState state = TabState::kNormal;

  /// True when the tab must never be slept automatically.
  bool SleepProtected() const {
    return pinned || audio_playing || excluded_from_sleep ||
           state == TabState::kSleeping || state == TabState::kClosing;
  }
};

}  // namespace odr

#endif  // ODRYSS_TABS_TAB_H_
