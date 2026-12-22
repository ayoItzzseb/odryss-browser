// ODRYSS - Embedded localhost HTTP server for the browser UI.
//
// The Chrome bootstrap does not render custom-scheme responses as HTML
// (verified during development; see ARCHITECTURE.md), so internal pages are
// served over http://127.0.0.1:<ephemeral>/. Security properties:
//   - Binds to 127.0.0.1 only (no external exposure).
//   - Ephemeral port, chosen at startup.
//   - Only whitelisted page names and safe relative paths are served.
//   - X-Frame-Options: DENY prevents embedding by remote pages.
#ifndef ODRYSS_UTIL_HTTP_SERVER_H_
#define ODRYSS_UTIL_HTTP_SERVER_H_

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

namespace odr {

class HttpServer {
 public:
  HttpServer() = default;
  ~HttpServer();

  HttpServer(const HttpServer&) = delete;
  HttpServer& operator=(const HttpServer&) = delete;

  /// Starts listening on 127.0.0.1 with an ephemeral port.
  /// |ui_dir| root of the UI files, |favicons_dir| for cached icons.
  /// Returns false when the socket could not be created.
  bool Start(const std::string& ui_dir, const std::string& favicons_dir);

  void Stop();

  /// e.g. "http://127.0.0.1:53421" (no trailing slash).
  const std::string& base_url() const { return base_url_; }
  uint16_t port() const { return port_; }

 private:
  void AcceptLoop();
  void HandleConnection(std::uintptr_t client_fd);

  std::uintptr_t listen_fd_ = static_cast<std::uintptr_t>(-1);
  std::atomic<bool> running_{false};
  std::thread accept_thread_;
  std::string ui_dir_;
  std::string favicons_dir_;
  std::string base_url_;
  uint16_t port_ = 0;
};

}  // namespace odr

#endif  // ODRYSS_UTIL_HTTP_SERVER_H_
