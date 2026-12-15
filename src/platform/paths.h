// ODRYSS - Platform paths (Windows + Linux implementations).
#ifndef ODRYSS_PLATFORM_PATHS_H_
#define ODRYSS_PLATFORM_PATHS_H_

#include <string>

namespace odr {

/// Directory containing the running executable (resources live next to it).
std::string GetExeDir();

/// Writable per-user application data root:
///   Windows: %LOCALAPPDATA%\ODRYSS
///   Linux:   $XDG_DATA_HOME/odryss  (fallback ~/.local/share/odryss)
std::string GetUserDir();

/// OS default downloads folder (may be empty when unavailable).
std::string GetDefaultDownloadDir();

/// Logs directory: <user_dir>/logs.
std::string GetLogsDir();

/// Profile data: <user_dir>/profile.
std::string GetProfileDir();

/// Extensions managed by ODRYSS: <user_dir>/extensions.
std::string GetExtensionsDir();

/// Favicon cache: <user_dir>/favicons.
std::string GetFaviconsDir();

/// UI resources: <exe_dir>/ui.
std::string GetUiDir();

/// Filters: <exe_dir>/assets/filters.
std::string GetFiltersDir();

/// Unique near-existing download target path (appends " (n)" when needed).
std::string MakeUniquePath(const std::string& path);

}  // namespace odr

#endif  // ODRYSS_PLATFORM_PATHS_H_
