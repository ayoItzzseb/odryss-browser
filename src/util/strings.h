// ODRYSS - String helpers shared across modules.
#ifndef ODRYSS_UTIL_STRINGS_H_
#define ODRYSS_UTIL_STRINGS_H_

#include <string>
#include <vector>

namespace odr {

/// Lowercase ASCII only (URL-host semantics; no locale traps).
std::string AsciiLower(const std::string& s);
std::string AsciiUpper(const std::string& s);

bool StartsWith(const std::string& s, const std::string& prefix);
bool EndsWith(const std::string& s, const std::string& suffix);
bool Contains(const std::string& haystack, const std::string& needle);

std::string Trim(const std::string& s);
std::vector<std::string> Split(const std::string& s, char sep);
std::string Join(const std::vector<std::string>& parts, const std::string& sep);
std::string ReplaceAll(const std::string& s, const std::string& from,
                       const std::string& to);

/// Percent-decodes |s| as UTF-8. Invalid escapes are passed through.
std::string UrlDecode(const std::string& s);

/// Path helpers that work on both Windows and POSIX separators.
std::string PathJoin(const std::string& a, const std::string& b);
std::string PathFileName(const std::string& path);
std::string PathExtension(const std::string& path);  // Lowercase, with dot.

/// Reads a whole file as bytes. Returns false on any failure.
bool ReadFileBytes(const std::string& path, std::string* out);

/// Writes a file atomically (tmp + rename) in text mode.
bool WriteFileBytes(const std::string& path, const std::string& data);

bool FileExists(const std::string& path);
bool DirExists(const std::string& path);
bool CreateDirRecursive(const std::string& path);
bool DeleteDirRecursive(const std::string& path);

}  // namespace odr

#endif  // ODRYSS_UTIL_STRINGS_H_
