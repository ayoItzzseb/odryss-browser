// ODRYSS - Localhost HTTP server implementation.
#include "util/http_server.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>

#include "util/log.h"
#include "util/strings.h"

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using SocketFd = SOCKET;
constexpr SocketFd kInvalidSocket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketFd = int;
constexpr SocketFd kInvalidSocket = -1;
#endif

#if defined(_MSC_VER)
// MSVC does not define POSIX ssize_t; SSIZE_T (basetsd.h, reached via
// winsock2.h) is the signed pointer-sized equivalent.
using ssize_t = SSIZE_T;
#endif

namespace odr {

namespace {

const char* const kAllowedPages[] = {
    "chrome", "start", "settings", "history", "bookmarks",
    "downloads", "extensions", "diagnostics", "error", "favicons",
    "suggest",
};

bool PageAllowed(const std::string& name) {
  for (const char* p : kAllowedPages) {
    if (name == p) return true;
  }
  return false;
}

std::string MimeTypeFor(const std::string& ext) {
  if (ext == ".html") return "text/html; charset=utf-8";
  if (ext == ".css") return "text/css; charset=utf-8";
  if (ext == ".js") return "text/javascript; charset=utf-8";
  if (ext == ".mjs") return "text/javascript; charset=utf-8";
  if (ext == ".json") return "application/json; charset=utf-8";
  if (ext == ".svg") return "image/svg+xml";
  if (ext == ".png") return "image/png";
  if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
  if (ext == ".webp") return "image/webp";
  if (ext == ".ico") return "image/x-icon";
  if (ext == ".woff2") return "font/woff2";
  if (ext == ".ttf") return "font/ttf";
  return "application/octet-stream";
}

void CloseSocket(SocketFd fd) {
#if defined(_WIN32)
  closesocket(fd);
#else
  ::close(fd);
#endif
}

bool ReadRequest(SocketFd fd, std::string* request_line, std::string* path) {
  std::string data;
  char buf[2048];
  // Read until the end of the request head (headers end at CRLFCRLF).
  while (data.find("\r\n\r\n") == std::string::npos && data.size() < 16384) {
    ssize_t got =
        ::recv(fd, buf, sizeof(buf), 0);
    if (got <= 0) break;
    data.append(buf, static_cast<size_t>(got));
  }
  size_t line_end = data.find("\r\n");
  if (line_end == std::string::npos) return false;
  *request_line = data.substr(0, line_end);
  // GET /path HTTP/1.1
  size_t sp1 = request_line->find(' ');
  size_t sp2 = request_line->rfind(' ');
  if (sp1 == std::string::npos || sp2 == sp1) return false;
  *path = request_line->substr(sp1 + 1, sp2 - sp1 - 1);
  return StartsWith(*request_line, "GET ");
}

}  // namespace

HttpServer::~HttpServer() {
  Stop();
}

bool HttpServer::Start(const std::string& ui_dir,
                       const std::string& favicons_dir) {
  ui_dir_ = ui_dir;
  favicons_dir_ = favicons_dir;

#if defined(_WIN32)
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
#endif

  SocketFd fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (fd == kInvalidSocket) return false;
  int reuse = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR,
               reinterpret_cast<const char*>(&reuse), sizeof(reuse));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;  // Ephemeral.
  if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
      ::listen(fd, 8) != 0) {
    CloseSocket(fd);
    return false;
  }
  socklen_t len = sizeof(addr);
  ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len);
  port_ = ntohs(addr.sin_port);
  base_url_ = "http://127.0.0.1:" + std::to_string(port_);
  listen_fd_ = static_cast<int>(fd);

  running_ = true;
  accept_thread_ = std::thread(&HttpServer::AcceptLoop, this);
  ODRLOG_INFO("http: UI server listening (ephemeral port)");
  return true;
}

void HttpServer::Stop() {
  if (!running_.exchange(false)) return;
  CloseSocket(static_cast<SocketFd>(listen_fd_));
  listen_fd_ = -1;
  if (accept_thread_.joinable()) {
    accept_thread_.join();
  }
#if defined(_WIN32)
  WSACleanup();
#endif
}

void HttpServer::AcceptLoop() {
  while (running_) {
    sockaddr_in peer{};
    socklen_t len = sizeof(peer);
    SocketFd client =
        ::accept(static_cast<SocketFd>(listen_fd_),
                 reinterpret_cast<sockaddr*>(&peer), &len);
    if (client == kInvalidSocket) {
      break;  // listen fd closed by Stop().
    }
    // Verify the peer is loopback (defense in depth).
    if (ntohl(peer.sin_addr.s_addr) != INADDR_LOOPBACK) {
      CloseSocket(client);
      continue;
    }
    HandleConnection(static_cast<int>(client));
  }
}

void HttpServer::HandleConnection(int client) {
  std::string request_line;
  std::string path;
  if (!ReadRequest(client, &request_line, &path)) {
    CloseSocket(client);
    return;
  }
  // Strip query string / fragment.
  size_t cut = path.find_first_of("?#");
  if (cut != std::string::npos) path = path.substr(0, cut);

  // Decode %XX escapes (safe subset; the base UI has none).
  std::string decoded;
  for (size_t i = 0; i < path.size(); ++i) {
    if (path[i] == '%' && i + 2 < path.size()) {
      decoded.push_back(
          static_cast<char>(std::strtol(path.substr(i + 1, 2).c_str(), nullptr, 16)));
      i += 2;
    } else {
      decoded.push_back(path[i]);
    }
  }

  // Resolve to a whitelisted page.
  std::string page = decoded.substr(1, decoded.find('/', 1) - 1);
  std::string rel = decoded.substr(decoded.find('/', 1) + 1);
  std::string body;
  std::string mime;

  bool ok = PageAllowed(page) || page == "shared";
  if (ok) {
    std::vector<std::string> parts;
    for (auto& part : Split(rel, '/')) {
      if (part.empty() || part == ".") continue;
      if (part == "..") { ok = false; break; }
      parts.push_back(part);
    }
    std::string joined = ok ? Join(parts, "/") : "";
    if (ok && joined.empty()) joined = "index.html";
    if (ok) {
      std::string full;
      std::string prefix;
      if (page == "favicons") {
        if (joined.find('/') != std::string::npos) {
          ok = false;
        } else {
          full = PathJoin(favicons_dir_, joined);
          prefix = PathJoin(favicons_dir_, "");
        }
      } else if (page == "shared") {
        // Common assets for the internal pages.
        full = PathJoin(PathJoin(ui_dir_, "shared"), joined);
        prefix = PathJoin(PathJoin(ui_dir_, "shared"), "");
      } else {
        full = PathJoin(PathJoin(ui_dir_, page), joined);
        prefix = PathJoin(PathJoin(ui_dir_, page), "");
      }
      if (ok && StartsWith(full, prefix) && FileExists(full)) {
        if (!ReadFileBytes(full, &body)) ok = false;
        else mime = MimeTypeFor(PathExtension(full));
      } else if (ok) {
        ok = false;
      }
    }
  }

  std::string response;
  if (!ok) {
    body =
        "<html><body><h1>404</h1><p>ODRYSS internal page not found.</p></body></html>";
    mime = "text/html; charset=utf-8";
    response = "HTTP/1.1 404 Not Found\r\n";
  } else {
    response = "HTTP/1.1 200 OK\r\n";
  }
  response += "Content-Type: " + mime + "\r\n";
  response += "X-Frame-Options: DENY\r\n";
  response += "Content-Security-Policy: default-src 'self'; script-src 'self'; "
              "style-src 'self' 'unsafe-inline'; img-src 'self' data: https:; "
              "connect-src 'self'; frame-ancestors 'none'\r\n";
  response += "Cache-Control: no-cache\r\n";
  response += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  response += "Connection: close\r\n\r\n";
  response += body;
  size_t sent = 0;
  while (sent < response.size()) {
    ssize_t n = ::send(client, response.data() + sent,
                       static_cast<int>(response.size() - sent), 0);
    if (n <= 0) break;
    sent += static_cast<size_t>(n);
  }
  CloseSocket(client);
}

}  // namespace odr
