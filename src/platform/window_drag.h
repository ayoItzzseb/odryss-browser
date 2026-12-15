// ODRYSS - Native window drag (frameless window move).
#ifndef ODRYSS_PLATFORM_WINDOW_DRAG_H_
#define ODRYSS_PLATFORM_WINDOW_DRAG_H_

namespace odr {

/// Starts a native move operation for the top-level window identified by
/// |window_handle| (CefWindowHandle is HWND on Windows). Must be called on
/// the UI thread. Returns false when the platform cannot initiate a drag.
bool BeginNativeWindowDrag(void* window_handle);

/// Toggles maximized state via the native window (used for double-click).
bool ToggleNativeWindowMaximize(void* window_handle);

}  // namespace odr

#endif  // ODRYSS_PLATFORM_WINDOW_DRAG_H_
