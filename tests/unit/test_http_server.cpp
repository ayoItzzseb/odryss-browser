// ODRYSS - HTTP server path-confinement regression tests.
#include "util/http_server.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "tests/unit/test_main.h"

namespace odr {
namespace {

std::string Get(const uint16_t port, const std::string& path) {
#if defined(_WIN32)
  const SOCKET socket_fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (socket_fd == INVALID_SOCKET) return {};
#else
  const int socket_fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (socket_fd < 0) return {};
#endif

  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = htons(port);
  if (::connect(socket_fd, reinterpret_cast<sockaddr*>(&address),
                static_cast<int>(sizeof(address))) != 0) {
#if defined(_WIN32)
    closesocket(socket_fd);
#else
    close(socket_fd);
#endif
    return {};
  }

  const std::string request = "GET " + path +
      " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
  std::size_t sent = 0;
  while (sent < request.size()) {
    const int count = ::send(socket_fd, request.data() + sent,
                             static_cast<int>(request.size() - sent), 0);
    if (count <= 0) break;
    sent += static_cast<std::size_t>(count);
  }

  std::string response;
  char buffer[2048];
  for (;;) {
    const int count = ::recv(socket_fd, buffer, sizeof(buffer), 0);
    if (count <= 0) break;
    response.append(buffer, static_cast<std::size_t>(count));
  }
#if defined(_WIN32)
  closesocket(socket_fd);
#else
  close(socket_fd);
#endif
  return response;
}

}  // namespace

ODR_TEST(http_server_confines_requests_to_page_roots) {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::string temp_name =
      std::string("odryss-http-test-") + "\xC3\xA9-" + std::to_string(stamp);
  const std::filesystem::path temp =
      std::filesystem::temp_directory_path() /
      std::filesystem::u8path(temp_name);
  const auto ui = temp / "ui";
  const auto start = ui / "start";
  const auto signal = ui / "signal";
  const auto favicons = temp / "favicons";
  std::error_code error;
  std::filesystem::create_directories(start, error);
  ODR_EXPECT(!error);
  if (error) return;
  std::filesystem::create_directories(signal, error);
  ODR_EXPECT(!error);
  if (error) {
    std::filesystem::remove_all(temp, error);
    return;
  }
  std::filesystem::create_directories(favicons, error);
  ODR_EXPECT(!error);
  if (error) {
    std::filesystem::remove_all(temp, error);
    return;
  }

  {
    std::ofstream page(start / "index.html", std::ios::binary);
    page << "safe-page";
    ODR_EXPECT(page.good());
  }
  {
    std::ofstream page(signal / "index.html", std::ios::binary);
    page << "signal-page";
    ODR_EXPECT(page.good());
  }
  const auto outside = temp / "outside.txt";
  {
    std::ofstream secret(outside, std::ios::binary);
    secret << "outside-secret";
    ODR_EXPECT(secret.good());
  }

  HttpServer server;
  const bool started = server.Start(ui.u8string(), favicons.u8string());
  ODR_EXPECT(started);
  if (started) {
    const std::string good = Get(server.port(), "/start/index.html");
    ODR_EXPECT(good.find("HTTP/1.1 200 OK") != std::string::npos);
    ODR_EXPECT(good.find("safe-page") != std::string::npos);

    // Signal is an intentionally exposed internal page, not a 404/placeholder.
    const std::string signal_page = Get(server.port(), "/signal/index.html");
    ODR_EXPECT(signal_page.find("HTTP/1.1 200 OK") != std::string::npos);
    ODR_EXPECT(signal_page.find("signal-page") != std::string::npos);

    const std::string encoded_backslash =
        Get(server.port(), "/start/%2e%2e%5coutside.txt");
    ODR_EXPECT(encoded_backslash.find("HTTP/1.1 404 Not Found") !=
               std::string::npos);
    const std::string traversal =
        Get(server.port(), "/start/%2e%2e/%2e%2e/outside.txt");
    ODR_EXPECT(traversal.find("HTTP/1.1 404 Not Found") != std::string::npos);
    const std::string malformed = Get(server.port(), "/start/%GG");
    ODR_EXPECT(malformed.find("HTTP/1.1 404 Not Found") != std::string::npos);

#if !defined(_WIN32)
    const auto symlink = start / "escape.txt";
    std::filesystem::create_symlink(outside, symlink, error);
    if (!error) {
      const std::string escaped = Get(server.port(), "/start/escape.txt");
      ODR_EXPECT(escaped.find("HTTP/1.1 404 Not Found") != std::string::npos);
    }
#endif

    // A local peer must not be able to hold the server's accept thread (and
    // application shutdown) indefinitely with an incomplete request header.
#if defined(_WIN32)
    const SOCKET stalled = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const bool socket_valid = stalled != INVALID_SOCKET;
#else
    const int stalled = ::socket(AF_INET, SOCK_STREAM, 0);
    const bool socket_valid = stalled >= 0;
#endif
    ODR_EXPECT(socket_valid);
    if (socket_valid) {
      sockaddr_in address{};
      address.sin_family = AF_INET;
      address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
      address.sin_port = htons(server.port());
      const bool connected =
          ::connect(stalled, reinterpret_cast<sockaddr*>(&address),
                    static_cast<int>(sizeof(address))) == 0;
      ODR_EXPECT(connected);
      if (connected) {
        const char partial[] = "GET /start/index.html HTTP/1.1\r\nHost: local\r\n";
        ODR_EXPECT(::send(stalled, partial, static_cast<int>(sizeof(partial) - 1),
                          0) > 0);
        const auto stop_started = std::chrono::steady_clock::now();
        server.Stop();
        const auto stop_duration = std::chrono::steady_clock::now() - stop_started;
        ODR_EXPECT(stop_duration < std::chrono::seconds(2));
      } else {
        server.Stop();
      }
#if defined(_WIN32)
      closesocket(stalled);
#else
      close(stalled);
#endif
    } else {
      server.Stop();
    }
  }
  std::filesystem::remove_all(temp, error);
}

}  // namespace odr
