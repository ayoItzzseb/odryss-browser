// ODRYSS - Linux frameless window drag (no-op stub).
//
// GTK could provide gtk_window_begin_move_drag, but ODRYSS does not link GTK
// directly; under most window managers Alt+drag works. Documented in
// LIMITATIONS.md. The stub exists so the code compiles and the bridge call
// degrades gracefully.
#include "platform/window_drag.h"

namespace odr {

bool BeginNativeWindowDrag(void* window_handle) {
  return false;
}

bool ToggleNativeWindowMaximize(void* window_handle) {
  return false;
}

}  // namespace odr
