// ODRYSS - Linux clipboard (not implemented: ODRYSS does not link GTK/X11
// clipboard code). Copy-address context menu entries are compiled out on
// this platform; see docs/LIMITATIONS.md.
#include "platform/clipboard.h"

namespace odr {

bool SetClipboardText(const std::string& /*utf8*/) { return false; }

}  // namespace odr
