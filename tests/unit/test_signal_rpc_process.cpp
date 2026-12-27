// ODRYSS - Signal child-process framing and failure-path tests.
#include "messaging/signal_rpc_process.h"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "tests/unit/test_main.h"

namespace odr {

namespace {

std::string CurrentExecutablePath() {
#if defined(_WIN32)
  std::vector<wchar_t> wide_path(32768);
  const DWORD length = GetModuleFileNameW(
      nullptr, wide_path.data(), static_cast<DWORD>(wide_path.size()));
  if (length == 0 || length >= wide_path.size()) return {};
  const int byte_count = WideCharToMultiByte(
      CP_UTF8, WC_ERR_INVALID_CHARS, wide_path.data(), static_cast<int>(length),
      nullptr, 0, nullptr, nullptr);
  if (byte_count <= 0) return {};
  std::string path(static_cast<std::size_t>(byte_count), '\0');
  if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide_path.data(),
                          static_cast<int>(length), path.data(), byte_count,
                          nullptr, nullptr) != byte_count) {
    return {};
  }
  return path;
#else
  std::vector<char> path(4096);
  const ssize_t length = readlink("/proc/self/exe", path.data(), path.size());
  if (length <= 0 || static_cast<std::size_t>(length) >= path.size()) return {};
  return std::string(path.data(), static_cast<std::size_t>(length));
#endif
}

}  // namespace

#if defined(_WIN32)
ODR_TEST(signal_process_launches_windows_batch_wrapper) {
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto directory = std::filesystem::temp_directory_path() /
      ("odryss-signal-batch-" + std::to_string(stamp));
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  ODR_EXPECT(!error);
  if (error) return;

  const auto launcher = directory / "signal-cli.bat";
  {
    std::ofstream script(launcher, std::ios::binary);
    script << "@echo off\r\n"
              "set /p request=\r\n"
              "echo %request%\r\n";
    ODR_EXPECT(script.good());
  }

  const std::string executable = launcher.u8string();
  ODR_EXPECT(SignalRpcProcess::IsExecutablePath(executable));
  std::mutex mutex;
  std::condition_variable condition;
  bool received = false;
  std::string response;
  SignalRpcProcess process;
  const bool started = process.Start(
      executable, directory.u8string(), [&](const std::string& line) {
        {
          std::lock_guard<std::mutex> lock(mutex);
          response = line;
          received = true;
        }
        condition.notify_one();
      });
  ODR_EXPECT(started);
  if (started) {
    const std::string request = "{\\"jsonrpc\\":\\"2.0\\",\\"id\\":7}";
    ODR_EXPECT(process.WriteLine(request));
    std::unique_lock<std::mutex> lock(mutex);
    const bool arrived = condition.wait_for(
        lock, std::chrono::seconds(3), [&] { return received; });
    ODR_EXPECT(arrived);
    if (arrived) ODR_EXPECT(response == request);
    lock.unlock();
    process.Stop();
  }
  std::filesystem::remove_all(directory, error);
}
#endif

ODR_TEST(signal_process_rejects_invalid_launch_and_framing) {
  SignalRpcProcess process;
  ODR_EXPECT(!process.running());
  ODR_EXPECT(!process.WriteLine("{}"));
  ODR_EXPECT(!process.Start("", "", [](const std::string&) {}));
  ODR_EXPECT(!process.Start("odryss-missing-signal-cli.exe", ".",
                            [](const std::string&) {}));
  ODR_EXPECT(!process.running());
  ODR_EXPECT(!process.WriteLine("{}"));
  ODR_EXPECT(!process.WriteLine("{\n}"));
  ODR_EXPECT(!process.WriteLine("{\r}"));
  ODR_EXPECT(!process.WriteLine(std::string("bad\0line", 8)));
  ODR_EXPECT(!process.WriteLine(std::string(1024 * 1024 + 1, 'x')));
  process.Stop();
  process.Stop();
  ODR_EXPECT(!process.running());
}

#if !defined(_WIN32)
ODR_TEST(signal_process_round_trips_a_json_line) {
  char directory_template[] = "/tmp/odryss-signal-test-XXXXXX";
  char* directory = mkdtemp(directory_template);
  ODR_EXPECT(directory != nullptr);
  if (!directory) return;

  const std::string executable = std::string(directory) + "/fake-signal-cli";
  {
    std::ofstream script(executable);
    script << "#!/bin/sh\n"
              "IFS= read -r request || exit 1\n"
              "printf '%s\\n' \"$request\"\n";
    if (!script.good()) {
      ODR_EXPECT(false);
      rmdir(directory);
      return;
    }
  }
  if (chmod(executable.c_str(), S_IRWXU) != 0) {
    ODR_EXPECT(false);
    unlink(executable.c_str());
    rmdir(directory);
    return;
  }
  ODR_EXPECT(SignalRpcProcess::IsExecutablePath(executable));
  ODR_EXPECT(!SignalRpcProcess::IsExecutablePath(directory));

  std::mutex mutex;
  std::condition_variable condition;
  bool received_line = false;
  std::string response;
  SignalRpcProcess process;
  const bool started = process.Start(
      executable, directory, [&](const std::string& line) {
        {
          std::lock_guard<std::mutex> lock(mutex);
          response = line;
          received_line = true;
        }
        condition.notify_one();
      });
  ODR_EXPECT(started);
  if (started) {
    const std::string request = "{\"jsonrpc\":\"2.0\",\"id\":1}";
    ODR_EXPECT(process.WriteLine(request));
    std::unique_lock<std::mutex> lock(mutex);
    const bool arrived = condition.wait_for(
        lock, std::chrono::seconds(2), [&] { return received_line; });
    ODR_EXPECT(arrived);
    ODR_EXPECT(response == request);
    lock.unlock();
    process.Stop();
  }

  unlink(executable.c_str());
  rmdir(directory);
}
#endif

ODR_TEST(signal_process_notifies_when_child_exits) {
  const std::string executable = CurrentExecutablePath();
  ODR_EXPECT(!executable.empty());
  if (executable.empty()) return;
  std::string child_executable = executable;
#if defined(_WIN32)
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto temp_dir = std::filesystem::temp_directory_path() /
      ("odryss-signal-child-" + std::to_string(stamp));
  std::error_code error;
  std::filesystem::create_directories(temp_dir, error);
  ODR_EXPECT(!error);
  if (error) return;
  const auto child_path = temp_dir / "signal-cli.exe";
  std::filesystem::copy_file(std::filesystem::u8path(executable), child_path,
                             std::filesystem::copy_options::overwrite_existing,
                             error);
  ODR_EXPECT(!error);
  if (error) {
    std::filesystem::remove_all(temp_dir, error);
    return;
  }
  child_executable = child_path.u8string();
#endif
  ODR_EXPECT(SignalRpcProcess::IsExecutablePath(child_executable));
  std::mutex mutex;
  std::condition_variable condition;
  bool exited = false;
  SignalRpcProcess process;
  const bool started = process.Start(
      child_executable, ".", [](const std::string&) {}, [&] {
        {
          std::lock_guard<std::mutex> lock(mutex);
          exited = true;
        }
        condition.notify_one();
      });
  ODR_EXPECT(started);
  if (started) {
    std::unique_lock<std::mutex> lock(mutex);
    ODR_EXPECT(condition.wait_for(lock, std::chrono::seconds(2),
                                  [&] { return exited; }));
    lock.unlock();
    process.Stop();
  }
#if defined(_WIN32)
  std::filesystem::remove_all(temp_dir, error);
#endif
}

}  // namespace odr
