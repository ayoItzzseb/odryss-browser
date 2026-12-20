// ODRYSS - Windows implementation of the updater platform port.
//
// Security rules implemented here:
//   * WinHTTP with the DEFAULT certificate validation - no
//     set-option-that-disables-cert-errors exists anywhere in this file;
//   * https only (the URL allow-list guarantees it, and WinHttpSendRequest
//     would fail the TLS handshake otherwise);
//   * no credentials are read, stored or sent;
//   * downloads land in "<dest>.part" and are renamed only when complete;
//   * SHA-256 runs incrementally over the stream (CNG/BCrypt).
#include "update/update_platform.h"

#include <windows.h>
#include <winhttp.h>

#include <bcrypt.h>

// NT_SUCCESS lives in ntstatus.h, which windows.h/bcrypt.h deliberately do
// not pull in. Re-declare it with the exact ntstatus.h definition instead of
// the WIN32_NO_STATUS include dance.
#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif

#include <cstdio>
#include <vector>

#include "util/log.h"
#include "util/strings.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace odr {
namespace update {

namespace {

std::wstring ToWide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  int len = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                static_cast<int>(utf8.size()), nullptr, 0);
  if (len <= 0) return std::wstring();
  std::wstring wide(len, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &wide[0], len);
  return wide;
}

std::string ToUtf8(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  int len = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                static_cast<int>(wide.size()), nullptr, 0,
                                nullptr, nullptr);
  if (len <= 0) return std::string();
  std::string out(len, '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                      &out[0], len, nullptr, nullptr);
  return out;
}

struct UrlParts {
  std::wstring host;
  INTERNET_PORT port = 443;
  std::wstring path;
  bool secure = true;
};

bool SplitUrl(const std::string& url, UrlParts* parts) {
  std::string lower = AsciiLower(url);
  bool https = lower.rfind("https://", 0) == 0;
  bool http = lower.rfind("http://", 0) == 0;
  if (!https && !http) return false;  // updater never speaks plain http
  std::string rest = url.substr(https ? 8 : 7);
  size_t path_start = rest.find('/');
  std::string authority =
      (path_start == std::string::npos) ? rest : rest.substr(0, path_start);
  parts->secure = https;
  parts->path = ToWide((path_start == std::string::npos) ? "/"
                                                          : rest.substr(path_start));
  parts->port = https ? 443 : 80;
  size_t colon = authority.rfind(':');
  if (colon != std::string::npos) {
    parts->host = ToWide(authority.substr(0, colon));
    parts->port = static_cast<INTERNET_PORT>(
        std::atoi(authority.substr(colon + 1).c_str()));
    if (parts->port == 0) parts->port = https ? 443 : 80;
  } else {
    parts->host = ToWide(authority);
  }
  if (!parts->secure) {
    // Defence in depth: plain http is only ever used by the loopback test
    // server (the URL allow-list enforces the same rule).
    std::string host = AsciiLower(authority.substr(
        0, colon == std::string::npos ? authority.size() : colon));
    if (host != "127.0.0.1" && host != "localhost") return false;
  }
  return !parts->host.empty();
}

std::string ShaHex(const BYTE* digest, DWORD len) {
  static const char* kHex = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (DWORD i = 0; i < len; ++i) {
    out.push_back(kHex[(digest[i] >> 4) & 0xF]);
    out.push_back(kHex[digest[i] & 0xF]);
  }
  return out;
}

class Sha256Stream {
 public:
  Sha256Stream() {
    if (FAILED(BCryptOpenAlgorithmProvider(&algo_, BCRYPT_SHA256_ALGORITHM,
                                           nullptr, 0))) {
      algo_ = nullptr;
      return;
    }
    if (FAILED(BCryptCreateHash(algo_, &hash_, nullptr, 0, nullptr, 0, 0))) {
      hash_ = nullptr;
    }
  }
  ~Sha256Stream() {
    if (hash_) BCryptDestroyHash(hash_);
    if (algo_) BCryptCloseAlgorithmProvider(algo_, 0);
  }
  bool valid() const { return hash_ != nullptr; }
  bool Update(const BYTE* data, ULONG len) {
    return hash_ && NT_SUCCESS(BCryptHashData(hash_, const_cast<PUCHAR>(data),
                                              len, 0));
  }
  bool Finish(std::string* hex) {
    if (!hash_) return false;
    BYTE digest[32];
    if (!NT_SUCCESS(BCryptFinishHash(hash_, digest, sizeof(digest), 0))) {
      return false;
    }
    *hex = ShaHex(digest, sizeof(digest));
    return true;
  }

 private:
  BCRYPT_ALG_HANDLE algo_ = nullptr;
  BCRYPT_HASH_HANDLE hash_ = nullptr;
};

// Opens a single HTTP(S) response; returns nullptr on transport failure.
struct WinHttpContext {
  HINTERNET session = nullptr, connect = nullptr, request = nullptr;
  ~WinHttpContext() {
    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    if (session) WinHttpCloseHandle(session);
  }
};

bool OpenRequest(const std::string& url, int timeout_ms, const wchar_t* verb,
                 WinHttpContext* ctx, std::string* error) {
  UrlParts parts;
  if (!SplitUrl(url, &parts)) {
    *error = "internal: URL did not pass the https allow-list shape check";
    return false;
  }
  ctx->session = WinHttpOpen(L"ODRYSS-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                             WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ctx->session) {
    *error = "could not initialize WinHTTP (error " +
             std::to_string(GetLastError()) + ")";
    return false;
  }
  WinHttpSetTimeouts(ctx->session, timeout_ms, timeout_ms, timeout_ms,
                     timeout_ms);
  ctx->connect = WinHttpConnect(ctx->session, parts.host.c_str(), parts.port, 0);
  if (!ctx->connect) {
    *error = "connection to " + ToUtf8(parts.host) + " failed (error " +
             std::to_string(GetLastError()) + ")";
    return false;
  }
  ctx->request = WinHttpOpenRequest(
      ctx->connect, verb, parts.path.c_str(), nullptr, WINHTTP_NO_REFERER,
      WINHTTP_DEFAULT_ACCEPT_TYPES,
      parts.secure ? WINHTTP_FLAG_SECURE : 0);
  if (!ctx->request) {
    *error = "could not build the HTTPS request (error " +
             std::to_string(GetLastError()) + ")";
    return false;
  }
  return true;
}

}  // namespace

bool PlatformUpdaterSupported() { return true; }

HttpResponse HttpGet(
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& headers,
    int timeout_ms) {
  HttpResponse out;
  WinHttpContext ctx;
  std::string err;
  if (!OpenRequest(url, timeout_ms, L"GET", &ctx, &err)) {
    out.error = err;
    return out;
  }
  std::wstring header_text;
  for (const auto& h : headers) {
    header_text += ToWide(h.first) + L": " + ToWide(h.second) + L"\r\n";
  }
  if (!WinHttpSendRequest(ctx.request,
                          header_text.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS
                                              : header_text.c_str(),
                          static_cast<DWORD>(header_text.size()),
                          WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
    DWORD e = GetLastError();
    if (e == ERROR_WINHTTP_SECURE_FAILURE) {
      out.error = "TLS certificate validation failed for the update server";
    } else {
      out.error = "request failed (error " + std::to_string(e) +
                  ") - offline or firewall?";
    }
    return out;
  }
  if (!WinHttpReceiveResponse(ctx.request, nullptr)) {
    out.error = "no response from the update server (error " +
                std::to_string(GetLastError()) + ")";
    return out;
  }
  DWORD status = 0, size = sizeof(status);
  WinHttpQueryHeaders(ctx.request,
                      WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                      WINHTTP_NO_HEADER_INDEX);
  out.ok = true;
  out.status = status;

  std::string body;
  for (;;) {
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(ctx.request, &available)) break;
    if (available == 0) break;
    if (static_cast<int64_t>(body.size()) + available > kMaxHttpGetBody) {
      out.error = "response body exceeds the size limit";
      return out;
    }
    std::vector<char> buf(available);
    DWORD read = 0;
    if (!WinHttpReadData(ctx.request, buf.data(), available, &read)) break;
    body.append(buf.data(), read);
    if (read == 0) break;
  }
  out.body = std::move(body);
  return out;
}

DownloadResult DownloadToFile(const std::string& url,
                              const std::string& dest_path,
                              int64_t max_bytes, const ProgressFn& on_progress,
                              std::atomic<bool>* cancel) {
  DownloadResult out;
  const std::wstring part_path = ToWide(dest_path + ".part");
  const std::wstring dest_wide = ToWide(dest_path);

  for (int attempt = 1; attempt <= 3; ++attempt) {
    if (cancel && cancel->load()) {
      out.cancelled = true;
      return out;
    }
    if (attempt > 1) Sleep(2000 * attempt);  // linear backoff

    DeleteFileW(part_path.c_str());
    HANDLE file = CreateFileW(part_path.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      out.error = "cannot create the download file (error " +
                  std::to_string(GetLastError()) + ")";
      return out;
    }

    WinHttpContext ctx;
    std::string err;
    if (!OpenRequest(url, 30000, L"GET", &ctx, &err)) {
      CloseHandle(file);
      out.error = err;
      return out;
    }
    if (!WinHttpSendRequest(ctx.request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
      CloseHandle(file);
      out.error = "download request failed (error " +
                  std::to_string(GetLastError()) + ")";
      continue;  // retry
    }
    if (!WinHttpReceiveResponse(ctx.request, nullptr)) {
      CloseHandle(file);
      out.error = "download server did not respond (error " +
                  std::to_string(GetLastError()) + ")";
      continue;
    }
    DWORD status = 0, status_size = sizeof(status);
    WinHttpQueryHeaders(ctx.request,
                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                        WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
      CloseHandle(file);
      out.error = "server returned HTTP " + std::to_string(status) +
                  " for the package download";
      return out;  // no point retrying a deterministic status
    }

    int64_t total = 0;
    {
      DWORD hdr_size = sizeof(DWORD);
      DWORD hdr = 0;
      if (WinHttpQueryHeaders(
              ctx.request,
              WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
              WINHTTP_HEADER_NAME_BY_INDEX, &hdr, &hdr_size,
              WINHTTP_NO_HEADER_INDEX)) {
        total = static_cast<int64_t>(hdr);
      }
    }

    Sha256Stream sha;
    if (!sha.valid()) {
      CloseHandle(file);
      out.error = "SHA-256 subsystem unavailable (CNG)";
      return out;
    }

    int64_t received = 0;
    bool failed = false;
    std::string fail_reason;
    int64_t last_progress_ms = 0;
    for (;;) {
      if (cancel && cancel->load()) {
        failed = true;
        fail_reason = "cancelled";
        out.cancelled = true;
        break;
      }
      DWORD available = 0;
      if (!WinHttpQueryDataAvailable(ctx.request, &available)) {
        failed = true;
        fail_reason = "connection lost mid-download (error " +
                      std::to_string(GetLastError()) + ")";
        break;
      }
      if (available == 0) break;
      std::vector<BYTE> buf(available);
      DWORD read = 0;
      if (!WinHttpReadData(ctx.request, buf.data(), available, &read) ||
          read == 0) {
        failed = true;
        fail_reason = "read failed mid-download (error " +
                      std::to_string(GetLastError()) + ")";
        break;
      }
      DWORD written = 0;
      if (!WriteFile(file, buf.data(), read, &written, nullptr) ||
          written != read) {
        failed = true;
        fail_reason = "disk write failed (error " +
                      std::to_string(GetLastError()) + ")";
        break;
      }
      if (!sha.Update(buf.data(), read)) {
        failed = true;
        fail_reason = "hash update failed";
        break;
      }
      received += read;
      if (received > max_bytes) {
        failed = true;
        fail_reason = "package exceeds the size limit";
        break;
      }
      int64_t now = static_cast<int64_t>(GetTickCount64());
      if (on_progress && now - last_progress_ms >= 250) {
        last_progress_ms = now;
        DownloadProgress p;
        p.received = received;
        p.total = total;
        if (!on_progress(p)) {
          failed = true;
          fail_reason = "cancelled";
          out.cancelled = true;
          break;
        }
      }
    }
    CloseHandle(file);

    if (failed) {
      if (out.cancelled) break;
      out.error = fail_reason;
      continue;  // retry from scratch
    }

    std::string hex;
    if (!sha.Finish(&hex)) {
      out.error = "could not finalize the package hash";
      continue;
    }
    // Atomic publish: complete + hashed -> final name.
    if (!MoveFileExW(part_path.c_str(), dest_wide.c_str(),
                     MOVEFILE_REPLACE_EXISTING)) {
      out.error = "could not move the finished download into place (error " +
                  std::to_string(GetLastError()) + ")";
      continue;
    }
    out.ok = true;
    out.bytes = received;
    out.sha256_hex = hex;
    return out;
  }

  DeleteFileW(part_path.c_str());  // never leave a partial file behind
  if (!out.cancelled && out.error.empty()) {
    out.error = "download failed after 3 attempts";
  }
  return out;
}

bool Sha256File(const std::string& path, std::string* hex_out) {
  HANDLE file = CreateFileW(ToWide(path).c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                            nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  Sha256Stream sha;
  if (!sha.valid()) {
    CloseHandle(file);
    return false;
  }
  std::vector<BYTE> buf(1 << 16);
  DWORD read = 0;
  BOOL ok = TRUE;
  while ((ok = ReadFile(file, buf.data(), static_cast<DWORD>(buf.size()),
                        &read, nullptr)) && read > 0) {
    if (!sha.Update(buf.data(), read)) {
      ok = FALSE;
      break;
    }
  }
  CloseHandle(file);
  if (!ok) return false;
  return sha.Finish(hex_out);
}

bool DeleteFileUtf8(const std::string& path) {
  return DeleteFileW(ToWide(path).c_str()) != 0;
}

int SpawnDetached(const std::string& exe, const std::string& args) {
  std::wstring cmdline = L"\"" + ToWide(exe) + L"\" " + ToWide(args);
  STARTUPINFOW si = {};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi = {};
  DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP |
                CREATE_BREAKAWAY_FROM_JOB;
  BOOL started = CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr,
                                FALSE, flags, nullptr, nullptr, &si, &pi);
  if (!started) {
    // Jobs without breakaway permission: retry without the flag.
    flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
    started = CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, FALSE,
                             flags, nullptr, nullptr, &si, &pi);
  }
  if (!started) {
    ODRLOG_ERROR("updater: could not spawn the helper (error %d)",
                 static_cast<int>(GetLastError()));
    return 0;
  }
  int pid = static_cast<int>(pi.dwProcessId);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return pid;
}

}  // namespace update
}  // namespace odr
