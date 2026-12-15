// ODRYSS - System clipboard (text write only).
#ifndef ODRYSS_PLATFORM_CLIPBOARD_H_
#define ODRYSS_PLATFORM_CLIPBOARD_H_

#include <string>

namespace odr {

/// Replaces the system clipboard contents with |utf8| text. Returns false when
/// the clipboard is unavailable or the platform has no implementation (the
/// Linux build currently has none; callers must not offer copy actions there).
bool SetClipboardText(const std::string& utf8);

}  // namespace odr

#endif  // ODRYSS_PLATFORM_CLIPBOARD_H_
