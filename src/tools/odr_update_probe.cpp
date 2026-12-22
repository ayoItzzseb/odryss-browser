// ODRYSS - update pipeline probe + loopback release server (console tool).
//
// Two modes, both used by scripts/test-updater.ps1 to prove the auto-updater
// works end to end without touching GitHub:
//
//   odryss_update_probe --check --channel stable --app-version 0.9.10
//                       --stage-dir <dir>
//       Runs the real production update path (UpdateConfig, HttpGet,
//       SelectRelease, Ed25519 signature verification, manifest validation,
//       package download, SHA-256 + checksums.txt cross-check) and prints a
//       JSON result line. Env: ODRYSS_UPDATE_TEST=1, ODRYSS_UPDATE_API_BASE
//       (and ODRYSS_UPDATE_PUBKEY when testing with a throwaway key).
//
//   odryss_update_probe --serve <dir> --feed <feed.json> --port <n>
//                       [--port-file <path>]
//       Serves <dir> over http://127.0.0.1:<port>/dl/<file> and the release
//       feed JSON at /repos/<owner>/<repo>/releases. Windows only (winsock).
//
// Exit codes: 0 ok, 1 check failed, 2 usage.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "update/ed25519.h"
#include "update/release_selector.h"
#include "update/update_config.h"
#include "update/update_key.h"
#include "update/update_manifest.h"
#include "update/update_platform.h"
#include "util/json.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#endif

namespace {

using namespace odr::update;

bool ReadWholeFile(const std::string& path, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  std::string data((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
  if (!in.good() && !in.eof()) return false;
  *out = std::move(data);
  return true;
}

std::string JsonEscape(const std::string& s) {
  std::string out;
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out.push_back(c);
        }
    }
  }
  return out;
}

void PrintResult(bool ok, const std::string& version, const std::string& tag,
                 const std::string& package_path, const std::string& sha256,
                 const std::string& error) {
  std::printf(
      "{\"ok\":%s,\"version\":\"%s\",\"tag\":\"%s\",\"packagePath\":\"%s\","
      "\"sha256\":\"%s\",\"error\":\"%s\"}\n",
      ok ? "true" : "false", JsonEscape(version).c_str(),
      JsonEscape(tag).c_str(), JsonEscape(package_path).c_str(),
      JsonEscape(sha256).c_str(), JsonEscape(error).c_str());
}

int Fail(const std::string& version, const std::string& error) {
  PrintResult(false, version, "", "", "", error);
  return 1;
}

bool EndsWithI(const std::string& s, const std::string& suffix) {
  if (s.size() < suffix.size()) return false;
  for (size_t i = 0; i < suffix.size(); ++i) {
    char a = s[s.size() - suffix.size() + i];
    char b = suffix[i];
    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
    if (a != b) return false;
  }
  return true;
}

std::string AsciiLower(std::string value) {
  for (char& c : value) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return value;
}

std::string TrimAscii(std::string value) {
  const size_t first = value.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return {};
  const size_t last = value.find_last_not_of(" \t\r\n");
  return value.substr(first, last - first + 1);
}

std::string UrlFileName(std::string url) {
  const size_t query = url.find_first_of("?#");
  if (query != std::string::npos) url.resize(query);
  const size_t slash = url.find_last_of('/');
  return slash == std::string::npos ? url : url.substr(slash + 1);
}

bool ChecksumMatchesAsset(const std::string& body, const std::string& hash,
                          const std::string& asset_name) {
  const std::string want_hash = AsciiLower(hash);
  const std::string want_name = AsciiLower(asset_name);
  size_t start = 0;
  while (start <= body.size()) {
    const size_t end = body.find('\n', start);
    std::string line = TrimAscii(body.substr(
        start, end == std::string::npos ? std::string::npos : end - start));
    if (!line.empty()) {
      const size_t split = line.find_first_of(" \t");
      const std::string line_hash = AsciiLower(
          split == std::string::npos ? line : line.substr(0, split));
      std::string name = split == std::string::npos
                             ? ""
                             : TrimAscii(line.substr(split + 1));
      if (!name.empty() && name.front() == '*') name.erase(name.begin());
      const size_t slash = name.find_last_of("/\\");
      if (slash != std::string::npos) name = name.substr(slash + 1);
      if (line_hash == want_hash && AsciiLower(name) == want_name) return true;
    }
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return false;
}

// ---------------------------------------------------------------------------
// --check
// ---------------------------------------------------------------------------
int RunCheck(const std::string& channel_name, const std::string& app_version,
             const std::string& stage_dir) {
  UpdateConfig cfg = UpdateConfig::FromEnvironment();
  Channel channel = Channel::kStable;
  if (!ChannelFromName(channel_name, &channel)) {
    return Fail("", "invalid --channel (stable|beta)");
  }

  std::vector<std::pair<std::string, std::string>> headers = {
      {"Accept", "application/vnd.github+json"},
  };
  HttpResponse feed_resp = HttpGet(cfg.ReleasesApiUrl(), headers, 15000);
  if (!feed_resp.ok) {
    return Fail("", "release feed unreachable: " + feed_resp.error);
  }
  if (feed_resp.status != 200) {
    return Fail("", "release feed returned HTTP " +
                        std::to_string(feed_resp.status));
  }
  auto feed = odr::json::Value::Parse(feed_resp.body);
  SelectedRelease sel = SelectRelease(feed.get(), channel, app_version, cfg);
  if (!sel.error.empty()) return Fail("", "release feed unusable: " + sel.error);
  if (!sel.found) return Fail("", "no newer signed release found in the feed");

  // Manifest + detached signature; verify BEFORE parsing.
  HttpResponse m = HttpGet(sel.manifest_url, {}, 15000);
  if (!m.ok || m.status != 200 || m.body.empty()) {
    return Fail(sel.version, "manifest download failed (HTTP " +
                                 std::to_string(m.status) + ")");
  }
  HttpResponse s = HttpGet(sel.signature_url, {}, 15000);
  if (!s.ok || s.status != 200 || s.body.empty()) {
    return Fail(sel.version, "signature download failed (HTTP " +
                                 std::to_string(s.status) + ")");
  }
  std::vector<uint8_t> pubkey;
  std::string key_error;
  if (!PinnedUpdateKey(&pubkey, &key_error)) {
    return Fail(sel.version, "signing key unavailable: " + key_error);
  }
  std::string sig_error;
  if (!VerifyManifestSignature(m.body, s.body, pubkey, &sig_error)) {
    return Fail(sel.version, sig_error);
  }
  UpdateManifest manifest;
  if (!UpdateManifest::ParseAndValidate(m.body, app_version, channel, cfg,
                                        &manifest)) {
    return Fail(sel.version, "manifest rejected: " + manifest.error);
  }
  if (manifest.installer_url != sel.package_url) {
    return Fail(sel.version, "manifest package URL does not match the release asset");
  }

  // Package download + hash verification.
  std::string package_path = stage_dir + "/odryss-" + manifest.version + ".zip";
  DownloadResult dl = DownloadToFile(manifest.installer_url, package_path,
                                     2LL * 1024 * 1024 * 1024, nullptr, nullptr);
  if (!dl.ok) return Fail(sel.version, "package download failed: " + dl.error);
  if (dl.sha256_hex != manifest.installer_sha256) {
    DeleteFileUtf8(package_path);
    return Fail(sel.version, "checksum mismatch: package does not match manifest SHA-256");
  }

  // checksums.txt must list the same hash for the exact published asset name.
  HttpResponse cs = HttpGet(sel.checksums_url, {}, 15000);
  if (!cs.ok || cs.status != 200) {
    DeleteFileUtf8(package_path);
    return Fail(sel.version, "checksums.txt download failed");
  }
  bool matched = ChecksumMatchesAsset(
      cs.body, dl.sha256_hex, UrlFileName(manifest.installer_url));
  if (!matched) {
    DeleteFileUtf8(package_path);
    return Fail(sel.version, "package is not listed in checksums.txt with a matching SHA-256");
  }

  PrintResult(true, manifest.version, sel.tag_name, package_path, dl.sha256_hex,
              "");
  return 0;
}

// ---------------------------------------------------------------------------
// --serve (Windows loopback HTTP/1.1, single-threaded, GET only)
// ---------------------------------------------------------------------------
#ifdef _WIN32
void SendAll(SOCKET s, const std::string& data) {
  size_t sent = 0;
  while (sent < data.size()) {
    int n = ::send(s, data.data() + sent,
                   static_cast<int>(data.size() - sent), 0);
    if (n <= 0) return;
    sent += static_cast<size_t>(n);
  }
}

void SendResponse(SOCKET s, int status, const std::string& reason,
                  const std::string& body) {
  std::string head = "HTTP/1.1 " + std::to_string(status) + " " + reason +
                     "\r\nContent-Type: application/octet-stream\r\n"
                     "Content-Length: " +
                     std::to_string(body.size()) +
                     "\r\nConnection: close\r\nCache-Control: no-store\r\n\r\n";
  SendAll(s, head);
  SendAll(s, body);
}

int RunServer(const std::string& dir, const std::string& feed_path,
              int port, const std::string& port_file) {
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    std::fprintf(stderr, "serve: WSAStartup failed\n");
    return 1;
  }
  SOCKET listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener == INVALID_SOCKET) {
    std::fprintf(stderr, "serve: socket() failed\n");
    return 1;
  }
  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(static_cast<u_short>(port));
  if (::bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
      ::listen(listener, 8) != 0) {
    std::fprintf(stderr, "serve: bind/listen on port %d failed\n", port);
    closesocket(listener);
    return 1;
  }
  int bound_port = 0;
  {
    sockaddr_in actual = {};
    int len = sizeof(actual);
    if (getsockname(listener, reinterpret_cast<sockaddr*>(&actual), &len) == 0) {
      bound_port = ntohs(actual.sin_port);
    }
  }
  std::printf("PORT=%d\n", bound_port);
  std::fflush(stdout);
  if (!port_file.empty()) {
    std::ofstream pf(port_file, std::ios::trunc);
    pf << bound_port << "\n";
  }

  // Serves forever; the caller terminates the process when the test is done.
  for (;;) {
    SOCKET client = ::accept(listener, nullptr, nullptr);
    if (client == INVALID_SOCKET) continue;
    std::string request;
    char buf[4096];
    while (request.find("\r\n\r\n") == std::string::npos &&
           request.size() < 64 * 1024) {
      int n = ::recv(client, buf, sizeof(buf), 0);
      if (n <= 0) break;
      request.append(buf, static_cast<size_t>(n));
    }
    // Request line: GET <path> HTTP/1.1
    std::string path;
    size_t sp1 = request.find(' ');
    size_t sp2 = (sp1 == std::string::npos) ? std::string::npos
                                             : request.find(' ', sp1 + 1);
    if (sp1 != std::string::npos && sp2 != std::string::npos) {
      path = request.substr(sp1 + 1, sp2 - sp1 - 1);
    }
    size_t q = path.find('?');
    if (q != std::string::npos) path = path.substr(0, q);

    if (EndsWithI(path, "/releases")) {
      std::string feed;
      if (ReadWholeFile(feed_path, &feed)) {
        SendResponse(client, 200, "OK", feed);
      } else {
        SendResponse(client, 500, "Internal Server Error", "");
      }
    } else if (path.rfind("/dl/", 0) == 0) {
      std::string rel = path.substr(4);
      bool traversal = rel.find("..") != std::string::npos ||
                       rel.find('\\') != std::string::npos ||
                       rel.find(':') != std::string::npos;
      std::string data;
      if (!traversal && !rel.empty() && ReadWholeFile(dir + "/" + rel, &data)) {
        SendResponse(client, 200, "OK", data);
      } else {
        SendResponse(client, 404, "Not Found", "");
      }
    } else {
      SendResponse(client, 404, "Not Found", "");
    }
    ::shutdown(client, SD_SEND);
    closesocket(client);
  }
  return 0;
}
#else
int RunServer(const std::string&, const std::string&, int, const std::string&) {
  std::fprintf(stderr, "serve mode is Windows-only\n");
  return 1;
}
#endif

int Usage() {
  std::fprintf(stderr,
               "usage:\n"
               "  odryss_update_probe --check --channel <stable|beta> "
               "--app-version <x.y.z> --stage-dir <dir>\n"
               "  odryss_update_probe --serve <dir> --feed <feed.json> "
               "[--port <n>] [--port-file <path>]\n");
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  bool check = false, serve = false;
  std::string channel = "stable", app_version = "0.0.0", stage_dir = ".";
  std::string serve_dir, feed_path, port_file;
  int port = 0;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&](std::string* out) -> bool {
      if (i + 1 >= argc) return false;
      *out = argv[++i];
      return true;
    };
    std::string v;
    if (a == "--check") check = true;
    else if (a == "--serve") { serve = true; if (!next(&serve_dir)) return Usage(); }
    else if (a == "--feed") { if (!next(&feed_path)) return Usage(); }
    else if (a == "--port") { if (!next(&v)) return Usage(); port = std::atoi(v.c_str()); }
    else if (a == "--port-file") { if (!next(&port_file)) return Usage(); }
    else if (a == "--channel") { if (!next(&channel)) return Usage(); }
    else if (a == "--app-version") { if (!next(&app_version)) return Usage(); }
    else if (a == "--stage-dir") { if (!next(&stage_dir)) return Usage(); }
    else return Usage();
  }
  if (serve) return RunServer(serve_dir, feed_path, port, port_file);
  if (check) return RunCheck(channel, app_version, stage_dir);
  return Usage();
}
