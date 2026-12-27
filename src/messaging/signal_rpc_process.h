#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

// Owns a signal-cli JSON-RPC child process. Executables are launched directly;
// Windows .bat/.cmd launchers use the system command processor with guarded
// paths and a kill-on-close Job Object. Stdout is delivered one bounded line
// at a time to the callback supplied to Start().
class SignalRpcProcess {
 public:
  using LineCallback = std::function<void(const std::string&)>;
  using ExitCallback = std::function<void()>;

  SignalRpcProcess();
  ~SignalRpcProcess();

  SignalRpcProcess(const SignalRpcProcess&) = delete;
  SignalRpcProcess& operator=(const SignalRpcProcess&) = delete;
  SignalRpcProcess(SignalRpcProcess&&) = delete;
  SignalRpcProcess& operator=(SignalRpcProcess&&) = delete;

  // Starts: executable --data-dir data_dir jsonRpc
  // Returns false if the child cannot be started or the arguments are invalid.
  bool Start(const std::string& executable, const std::string& data_dir,
             LineCallback line_callback, ExitCallback exit_callback = {});

  // Writes one JSON-RPC request line (without an embedded CR or LF).
  bool WriteLine(const std::string& line);

  // Stops and reaps the child, then waits for the output reader to finish.
  void Stop();

  bool running() const;

  // Finds an installed signal-cli executable/launcher, or returns empty.
  static std::string FindSignalCliExecutable();
  // Checks that a configured path points to a runnable executable.
  static bool IsExecutablePath(const std::string& path);

 private:
  struct State;
  static void ReaderLoop(const std::shared_ptr<State>& state);

  mutable std::mutex lifecycle_mutex_;
  std::shared_ptr<State> state_;
  std::thread reader_thread_;
};
