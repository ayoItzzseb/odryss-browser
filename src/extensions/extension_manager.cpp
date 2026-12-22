// ODRYSS - Extension manager implementation.
#include "extensions/extension_manager.h"

#include <ctime>
#include <functional>
#include <string>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#include "platform/paths.h"
#include "storage/database.h"
#include "util/json.h"
#include "util/log.h"
#include "util/strings.h"

namespace odr {
namespace {

#if defined(_WIN32)
std::wstring Utf8ToWide(const std::string& utf8) {
  if (utf8.empty()) return {};
  const int length = MultiByteToWideChar(
      CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
      static_cast<int>(utf8.size()), nullptr, 0);
  if (length <= 0) return {};
  std::wstring wide(static_cast<std::size_t>(length), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                          static_cast<int>(utf8.size()), wide.data(), length) !=
      length) {
    return {};
  }
  return wide;
}

std::string WideToUtf8(const wchar_t* wide) {
  if (!wide || !*wide) return {};
  const int wide_length = lstrlenW(wide);
  const int byte_length = WideCharToMultiByte(
      CP_UTF8, WC_ERR_INVALID_CHARS, wide, wide_length, nullptr, 0, nullptr,
      nullptr);
  if (byte_length <= 0) return {};
  std::string utf8(static_cast<std::size_t>(byte_length), '\0');
  if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, wide_length,
                          utf8.data(), byte_length, nullptr, nullptr) !=
      byte_length) {
    return {};
  }
  return utf8;
}
#endif

}  // namespace

ExtensionManager::ExtensionManager(Database* db, SettingsService* settings)
    : db_(db), settings_(settings), extensions_dir_(GetExtensionsDir()) {}

ExtensionManager::ExtensionInfo ExtensionManager::ReadManifest(
    const std::string& dir_path, const std::string& dir_name) {
  ExtensionInfo info;
  info.id = dir_name;
  info.path = dir_path;

  std::string manifest_path = PathJoin(dir_path, "manifest.json");
  std::string manifest_raw;
  if (!ReadFileBytes(manifest_path, &manifest_raw)) {
    info.error = "manifest.json missing or unreadable";
    return info;
  }
  auto manifest = json::Value::Parse(manifest_raw);
  if (!manifest || !manifest->IsObject()) {
    info.error = "manifest.json is not valid JSON";
    return info;
  }
  info.name = manifest->Get("name")->AsString(dir_name);
  info.version = manifest->Get("version")->AsString("");
  info.manifest_version = static_cast<int>(manifest->Get("manifest_version")->AsInt(0));
  auto perms = manifest->Get("permissions");
  for (size_t i = 0; i < perms->Size(); ++i) {
    std::string p = perms->At(i)->AsString("");
    if (!p.empty()) info.permissions.push_back(p);
  }
  auto opt = manifest->Get("optional_permissions");
  for (size_t i = 0; i < opt->Size(); ++i) {
    std::string p = opt->At(i)->AsString("");
    if (!p.empty()) info.permissions.push_back(p + " (optional)");
  }

  // Enabled state from the database.
  if (db_) {
    auto stmt = db_->Prepare("SELECT enabled FROM extensions WHERE id=?");
    stmt.Bind(1, info.id);
    if (stmt.Step() == 100) {
      info.enabled = stmt.ColumnInt(0) != 0;
    } else {
      info.enabled = true;  // New extension: enabled by default.
      auto ins = db_->Prepare(
          "INSERT INTO extensions(id, path, name, version, manifest_version, "
          "enabled, permissions_json, error, added_ms) "
          "VALUES(?,?,?,?,?,?,?,?,'0')");
      ins.Bind(1, info.id);
      ins.Bind(2, info.path);
      ins.Bind(3, info.name);
      ins.Bind(4, info.version);
      ins.Bind(5, static_cast<int64_t>(info.manifest_version));
      ins.Bind(6, static_cast<int64_t>(1));
      auto perm_arr = json::Value::Array();
      for (const auto& p : info.permissions) perm_arr->Push(json::MakeString(p));
      ins.Bind(7, perm_arr->Serialize());
      ins.Bind(8, info.error);
      ins.Bind(9, static_cast<int64_t>(std::time(nullptr)) * 1000);
      ins.Step();
    }
  }
  return info;
}

void ExtensionManager::ScanAndLoad() {
  extensions_.clear();
  if (!DirExists(extensions_dir_)) return;

#if defined(_WIN32)
  std::wstring pattern = Utf8ToWide(extensions_dir_);
  if (pattern.empty()) return;
  pattern += L"\\*";
  WIN32_FIND_DATAW fd{};
  HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return;
  do {
    std::string name = WideToUtf8(fd.cFileName);
    if (name.empty()) continue;
    if (name == "." || name == "..") continue;
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
    extensions_.push_back(ReadManifest(PathJoin(extensions_dir_, name), name));
  } while (FindNextFileW(h, &fd));
  FindClose(h);
#else
  DIR* dir = opendir(extensions_dir_.c_str());
  if (!dir) return;
  struct dirent* entry;
  while ((entry = readdir(dir)) != nullptr) {
    std::string name = entry->d_name;
    if (name == "." || name == "..") continue;
    std::string full = PathJoin(extensions_dir_, name);
    struct stat st;
    if (stat(full.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
    extensions_.push_back(ReadManifest(full, name));
  }
  closedir(dir);
#endif

  int loaded = 0;
  for (const auto& e : extensions_) {
    if (e.enabled && e.error.empty()) ++loaded;
    if (!e.error.empty()) {
      ODRLOG_WARN("extensions: %s has an invalid manifest", e.id.c_str());
    }
  }
  ODRLOG_INFO("extensions: %zu registered, %d will be requested at startup",
              extensions_.size(), loaded);
}

std::string ExtensionManager::CommandLineValue() const {
  std::vector<std::string> paths;
  for (const auto& e : extensions_) {
    if (e.enabled && e.error.empty()) {
      paths.push_back(e.path);
    }
  }
  return Join(paths, ",");
}

std::vector<ExtensionManager::ExtensionInfo> ExtensionManager::List() const {
  return extensions_;
}

bool ExtensionManager::SetEnabled(const std::string& id, bool enabled) {
  for (auto& e : extensions_) {
    if (e.id == id) {
      e.enabled = enabled;
      if (db_) {
        auto stmt = db_->Prepare("UPDATE extensions SET enabled=? WHERE id=?");
        stmt.Bind(1, enabled ? static_cast<int64_t>(1) : static_cast<int64_t>(0));
        stmt.Bind(2, id);
        stmt.Step();
      }
      return true;
    }
  }
  return false;
}

std::string ExtensionManager::ImportFromDirectory(const std::string& source_dir) {
  std::string manifest = PathJoin(source_dir, "manifest.json");
  if (!FileExists(manifest)) {
    return "The selected folder does not contain manifest.json";
  }
  std::string raw;
  if (!ReadFileBytes(manifest, &raw)) {
    return "manifest.json could not be read";
  }
  auto parsed = json::Value::Parse(raw);
  if (!parsed || !parsed->IsObject()) {
    return "manifest.json is not valid JSON";
  }

  // Use the manifest "name" (or the folder name) as the managed id so
  // re-imports of the same extension overwrite cleanly.
  std::string id = parsed->Get("name")->AsString(PathFileName(source_dir));
  std::string sanitized;
  for (char c : id) {
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
    if (ok) sanitized.push_back(c);
    else sanitized.push_back('_');
  }
  if (sanitized.empty()) return "Extension has no usable name";
  std::string dest = PathJoin(extensions_dir_, sanitized);
  if (DirExists(dest)) {
    DeleteDirRecursive(dest);
  }
  if (!CreateDirRecursive(dest)) {
    return "Cannot create the managed extension folder";
  }

  // Copy the tree (files + subdirectories).
  size_t copied = 0;
  std::function<bool(const std::string&, const std::string&)> copy_tree =
      [&](const std::string& src, const std::string& dst) -> bool {
    if (!CreateDirRecursive(dst)) return false;
#if defined(_WIN32)
    std::wstring pat = Utf8ToWide(src);
    if (pat.empty()) return false;
    pat += L"\\*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool copy_ok = true;
    do {
      std::string name = WideToUtf8(fd.cFileName);
      if (name.empty()) {
        copy_ok = false;
        break;
      }
      if (name == "." || name == "..") continue;
      std::string s = PathJoin(src, name);
      std::string d = PathJoin(dst, name);
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        if (!copy_tree(s, d)) {
          copy_ok = false;
          break;
        }
      } else {
        std::string data;
        if (!ReadFileBytes(s, &data) || !WriteFileBytes(d, data)) {
          copy_ok = false;
          break;
        }
        ++copied;
      }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return copy_ok;
#else
    DIR* dir = opendir(src.c_str());
    if (!dir) return false;
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
      std::string name = entry->d_name;
      if (name == "." || name == "..") continue;
      std::string s = PathJoin(src, name);
      std::string d = PathJoin(dst, name);
      struct stat st;
      if (stat(s.c_str(), &st) != 0) continue;
      if (S_ISDIR(st.st_mode)) {
        if (!copy_tree(s, d)) {
          closedir(dir);
          return false;
        }
      } else {
        std::string data;
        if (!ReadFileBytes(s, &data)) continue;
        WriteFileBytes(d, data);
        ++copied;
      }
    }
    closedir(dir);
    return true;
#endif
  };
  if (!copy_tree(source_dir, dest) || copied == 0) {
    DeleteDirRecursive(dest);
    return "Extension files could not be copied";
  }

  ScanAndLoad();
  return "";
}

bool ExtensionManager::Remove(const std::string& id) {
  for (auto it = extensions_.begin(); it != extensions_.end(); ++it) {
    if (it->id == id) {
      DeleteDirRecursive(it->path);
      extensions_.erase(it);
      if (db_) {
        auto stmt = db_->Prepare("DELETE FROM extensions WHERE id=?");
        stmt.Bind(1, id);
        stmt.Step();
      }
      return true;
    }
  }
  return false;
}

}  // namespace odr
