// ODRYSS - String helper implementation. See strings.h.
#include "util/strings.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <sstream>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace odr {

#if defined(_WIN32)
namespace {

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

bool DeleteDirRecursiveWide(const std::wstring& path) {
  std::wstring pattern = path;
  if (pattern.empty() || (pattern.back() != L'\\' && pattern.back() != L'/')) {
    pattern.push_back(L'\\');
  }
  pattern.push_back(L'*');

  WIN32_FIND_DATAW entry{};
  HANDLE search = FindFirstFileW(pattern.c_str(), &entry);
  if (search == INVALID_HANDLE_VALUE) return false;

  bool ok = true;
  do {
    const std::wstring name(entry.cFileName);
    if (name == L"." || name == L"..") continue;
    std::wstring child = path;
    if (child.empty() || (child.back() != L'\\' && child.back() != L'/')) {
      child.push_back(L'\\');
    }
    child += name;

    if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      if ((entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        ok = (RemoveDirectoryW(child.c_str()) != 0) && ok;
      } else {
        ok = DeleteDirRecursiveWide(child) && ok;
      }
    } else {
      ok = (DeleteFileW(child.c_str()) != 0) && ok;
    }
  } while (FindNextFileW(search, &entry));
  FindClose(search);
  return (RemoveDirectoryW(path.c_str()) != 0) && ok;
}

}  // namespace
#endif

std::string AsciiLower(const std::string& s) {
  std::string out = s;
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : static_cast<char>(c);
  });
  return out;
}

std::string AsciiUpper(const std::string& s) {
  std::string out = s;
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : static_cast<char>(c);
  });
  return out;
}

bool StartsWith(const std::string& s, const std::string& prefix) {
  return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool EndsWith(const std::string& s, const std::string& suffix) {
  return s.size() >= suffix.size() &&
         s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool Contains(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

std::string Trim(const std::string& s) {
  size_t b = 0;
  size_t e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

std::vector<std::string> Split(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : s) {
    if (c == sep) {
      out.push_back(cur);
      cur.clear();
    } else {
      cur.push_back(c);
    }
  }
  out.push_back(cur);
  return out;
}

std::string Join(const std::vector<std::string>& parts, const std::string& sep) {
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i > 0) out += sep;
    out += parts[i];
  }
  return out;
}

std::string ReplaceAll(const std::string& s, const std::string& from,
                       const std::string& to) {
  if (from.empty()) return s;
  std::string out = s;
  size_t pos = 0;
  while ((pos = out.find(from, pos)) != std::string::npos) {
    out.replace(pos, from.size(), to);
    pos += to.size();
  }
  return out;
}

std::string UrlDecode(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c == '%' && i + 2 < s.size()) {
      auto hex = [](char h) -> int {
        if (h >= '0' && h <= '9') return h - '0';
        if (h >= 'a' && h <= 'f') return h - 'a' + 10;
        if (h >= 'A' && h <= 'F') return h - 'A' + 10;
        return -1;
      };
      int hi = hex(s[i + 1]);
      int lo = hex(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(c == '+' ? ' ' : c);
  }
  return out;
}

std::string PathJoin(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  char last = a[a.size() - 1];
  if (last == '/' || last == '\\') return a + b;
  return a + "/" + b;
}

std::string PathFileName(const std::string& path) {
  size_t pos = path.find_last_of("/\\");
  return pos == std::string::npos ? path : path.substr(pos + 1);
}

std::string PathExtension(const std::string& path) {
  std::string name = PathFileName(path);
  size_t pos = name.find_last_of('.');
  if (pos == std::string::npos || pos == 0) return "";
  return AsciiLower(name.substr(pos));
}

bool ReadFileBytes(const std::string& path, std::string* out) {
#if defined(_WIN32)
  const std::wstring wide_path = Utf8ToWide(path);
  FILE* f = wide_path.empty() ? nullptr : _wfopen(wide_path.c_str(), L"rb");
#else
  FILE* f = std::fopen(path.c_str(), "rb");
#endif
  if (!f) return false;
  std::fseek(f, 0, SEEK_END);
  long size = std::ftell(f);
  if (size < 0) {
    std::fclose(f);
    return false;
  }
  std::fseek(f, 0, SEEK_SET);
  out->resize(static_cast<size_t>(size));
  size_t got = size > 0 ? std::fread(&(*out)[0], 1, static_cast<size_t>(size), f) : 0;
  std::fclose(f);
  return got == static_cast<size_t>(size);
}

bool WriteFileBytes(const std::string& path, const std::string& data) {
  std::string tmp = path + ".tmp";
#if defined(_WIN32)
  const std::wstring wide_tmp = Utf8ToWide(tmp);
  const std::wstring wide_path = Utf8ToWide(path);
  if (wide_tmp.empty() || wide_path.empty()) return false;
  FILE* f = _wfopen(wide_tmp.c_str(), L"wb");
#else
  FILE* f = std::fopen(tmp.c_str(), "wb");
#endif
  if (!f) return false;
  size_t wrote = data.empty() ? 0 : std::fwrite(data.data(), 1, data.size(), f);
  bool ok = std::fclose(f) == 0 && wrote == data.size();
  if (!ok) {
#if defined(_WIN32)
    DeleteFileW(wide_tmp.c_str());
#else
    std::remove(tmp.c_str());
#endif
    return false;
  }
#if defined(_WIN32)
  if (MoveFileExW(wide_tmp.c_str(), wide_path.c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    return true;
  }
  DeleteFileW(wide_tmp.c_str());
  return false;
#else
  std::remove(path.c_str());
  return std::rename(tmp.c_str(), path.c_str()) == 0;
#endif
}

bool FileExists(const std::string& path) {
#if defined(_WIN32)
  const std::wstring wide_path = Utf8ToWide(path);
  FILE* f = wide_path.empty() ? nullptr : _wfopen(wide_path.c_str(), L"rb");
#else
  FILE* f = std::fopen(path.c_str(), "rb");
#endif
  if (!f) return false;
  std::fclose(f);
  return true;
}

bool DirExists(const std::string& path) {
#if defined(_WIN32)
  const std::wstring wide_path = Utf8ToWide(path);
  if (wide_path.empty()) return false;
  DWORD attr = GetFileAttributesW(wide_path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
#else
  struct stat st;
  return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

bool CreateDirRecursive(const std::string& path) {
  if (path.empty()) return false;
#if defined(_WIN32)
  const std::wstring wide_path = Utf8ToWide(path);
  if (wide_path.empty()) return false;
  DWORD attr = GetFileAttributesW(wide_path.c_str());
  if (attr != INVALID_FILE_ATTRIBUTES) return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
  struct stat st;
  if (::stat(path.c_str(), &st) == 0) return S_ISDIR(st.st_mode);
#endif
  std::string parent;
  size_t pos = path.find_last_of("/\\");
  if (pos != std::string::npos && pos > 0) parent = path.substr(0, pos);
  if (!parent.empty() && parent != path) {
    if (!CreateDirRecursive(parent)) return false;
  }
#if defined(_WIN32)
  if (CreateDirectoryW(wide_path.c_str(), nullptr)) return true;
  if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
  attr = GetFileAttributesW(wide_path.c_str());
  return attr != INVALID_FILE_ATTRIBUTES &&
         (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
  return ::mkdir(path.c_str(), 0755) == 0 || errno == EEXIST;
#endif
}

bool DeleteDirRecursive(const std::string& path) {
#if defined(_WIN32)
  const std::wstring wide_path = Utf8ToWide(path);
  return !wide_path.empty() && DeleteDirRecursiveWide(wide_path);
#else
  DIR* dir = ::opendir(path.c_str());
  if (dir) {
    struct dirent* entry;
    while ((entry = ::readdir(dir)) != nullptr) {
      std::string name = entry->d_name;
      if (name == "." || name == "..") continue;
      std::string child = path + "/" + name;
      struct stat st;
      if (::lstat(child.c_str(), &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
          DeleteDirRecursive(child);
        } else {
          ::unlink(child.c_str());
        }
      }
    }
    ::closedir(dir);
  }
  return ::rmdir(path.c_str()) == 0;
#endif
}

}  // namespace odr
