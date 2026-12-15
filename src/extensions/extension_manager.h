// ODRYSS - Extension manager.
//
// CEF 126+ removed the C-level extension API from binary distributions;
// extensions are loaded through Chromium's native --load-extension switch,
// which CEF's unified Chrome bootstrap honors. This manager:
//   - scans the managed extensions directory at startup,
//   - validates + parses manifest.json for display,
//   - appends --load-extension for enabled extensions before CefInitialize,
//   - persists enable/disable state and errors in SQLite.
//
// See docs/EXTENSIONS.md for the honest capability matrix.
#ifndef ODRYSS_EXTENSIONS_EXTENSION_MANAGER_H_
#define ODRYSS_EXTENSIONS_EXTENSION_MANAGER_H_

#include <map>
#include <string>
#include <vector>

namespace odr {

class Database;
class SettingsService;

class ExtensionManager {
 public:
  struct ExtensionInfo {
    std::string id;              // Directory name.
    std::string path;            // Absolute path.
    std::string name;
    std::string version;
    int manifest_version = 0;    // 0 = unknown/invalid manifest.
    bool enabled = false;
    std::vector<std::string> permissions;
    std::string error;
  };

  ExtensionManager(Database* db, SettingsService* settings);

  /// Scans the managed extensions dir and refreshes the in-memory list.
  /// Call before CefInitialize so command-line switches are correct.
  void ScanAndLoad();

  /// Value for Chromium's --load-extension switch (empty when none enabled).
  std::string CommandLineValue() const;

  // UI operations (odrss://extensions page).
  std::vector<ExtensionInfo> List() const;
  bool SetEnabled(const std::string& id, bool enabled);
  /// Imports (copies) an unpacked extension from |source_dir|. Returns error
  /// text; empty on success.
  std::string ImportFromDirectory(const std::string& source_dir);
  bool Remove(const std::string& id);

  /// True when at least one extension has been registered (for diagnostics).
  bool HasExtensions() const { return !extensions_.empty(); }

 private:
  ExtensionInfo ReadManifest(const std::string& dir_path,
                             const std::string& dir_name);

  Database* db_;
  SettingsService* settings_;
  std::vector<ExtensionInfo> extensions_;
  std::string extensions_dir_;
};

}  // namespace odr

#endif  // ODRYSS_EXTENSIONS_EXTENSION_MANAGER_H_
