// ODRYSS - Windows frameless window drag.
#include "platform/window_drag.h"

#include <windows.h>

namespace odr {

bool BeginNativeWindowDrag(void* window_handle) {
  HWND hwnd = static_cast<HWND>(window_handle);
  if (!hwnd) return false;

  // The bridge call is asynchronous, so by the time it lands the user may
  // already have released the button. Starting a move loop with nothing held
  // would leave the window glued to the cursor until the next click.
  if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) {
    return false;
  }

  POINT pt;
  if (!GetCursorPos(&pt)) return false;

  // Restore a maximized window first and keep the cursor over its title strip
  // (standard Windows "drag a maximized window to unmaximize" behaviour).
  if (IsZoomed(hwnd)) {
    ShowWindow(hwnd, SW_RESTORE);
    RECT rc;
    if (GetWindowRect(hwnd, &rc)) {
      SetWindowPos(hwnd, nullptr, pt.x - (rc.right - rc.left) / 2, pt.y - 16,
                   0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
  }

  // Same request CEF's own draggable regions use. It MUST be posted: sending
  // WM_SYSCOMMAND synchronously from inside the bridge callback runs user32's
  // modal move loop nested inside the IPC handler, where the window never
  // actually moves (that was the "window cannot be dragged" bug).
  ReleaseCapture();
  PostMessage(hwnd, WM_SYSCOMMAND, SC_MOVE | HTCAPTION, 0);
  return true;
}

bool ToggleNativeWindowMaximize(void* window_handle) {
  HWND hwnd = static_cast<HWND>(window_handle);
  if (!hwnd) return false;
  if (IsZoomed(hwnd)) {
    ShowWindow(hwnd, SW_RESTORE);
  } else {
    ShowWindow(hwnd, SW_MAXIMIZE);
  }
  return true;
}

}  // namespace odr
