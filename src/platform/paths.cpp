// ODRYSS - Derived path helpers (platform independent).
#include "platform/paths.h"

#include "util/strings.h"

namespace odr {

std::string GetLogsDir() {
  return PathJoin(GetUserDir(), "logs");
}

std::string GetProfileDir() {
  return PathJoin(GetUserDir(), "profile");
}

std::string GetExtensionsDir() {
  return PathJoin(GetUserDir(), "extensions");
}

std::string GetFaviconsDir() {
  return PathJoin(GetUserDir(), "favicons");
}

std::string GetUiDir() {
  return PathJoin(GetExeDir(), "ui");
}

std::string GetFiltersDir() {
  return PathJoin(PathJoin(GetExeDir(), "assets"), "filters");
}

}  // namespace odr
