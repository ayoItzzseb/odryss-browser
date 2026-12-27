#include "signal_rpc_process.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <sys/stat.h>
#endif

namespace {
constexpr std::size_t kMaxLineBytes = 1024 * 1024;
constexpr std::size_t kReadBufferBytes = 4096;

#if defined(_WIN32)

std::wstring Utf8ToWide(const std::string& text) {
  if (text.empty()) return std::wstring();
  const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                        text.data(),
                                        static_cast<int>(text.size()), nullptr, 0);
  if (count <= 0) return std::wstring();
  std::wstring result(static_cast<std::size_t>(count), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                          static_cast<int>(text.size()), result.data(), count) !=
      count) {
    return std::wstring();
  }
  return result;
}

std::string WideToUtf8(const std::wstring& text) {
  if (text.empty()) return std::string();
  const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                        text.data(),
                                        static_cast<int>(text.size()), nullptr, 0,
                                        nullptr, nullptr);
  if (count <= 0) return std::string();
  std::string result(static_cast<std::size_t>(count), '\0');
  if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                          static_cast<int>(text.size()), result.data(), count,
                          nullptr, nullptr) != count) {
    return std::string();
  }
  return result;
}

std::wstring QuoteWindowsArgument(const std::wstring& argument) {
  std::wstring quoted(1, L'"');
  std::size_t backslashes = 0;
  for (wchar_t character : argument) {
    if (character == L'\\') {
      ++backslashes;
      continue;
    }
    if (character == L'"') {
      quoted.append(backslashes * 2 + 1, L'\\');
      quoted.push_back(L'"');
      backslashes = 0;
      continue;
    }
    quoted.append(backslashes, L'\\');
    backslashes = 0;
    quoted.push_back(character);
  }
  quoted.append(backslashes * 2, L'\\');
  quoted.push_back(L'"');
  return quoted;
}

bool IsBatchLauncher(const std::wstring& path) {
  if (path.size() < 4) return false;
  const std::wstring suffix = path.substr(path.size() - 4);
  return _wcsicmp(suffix.c_str(), L".bat") == 0 ||
         _wcsicmp(suffix.c_str(), L".cmd") == 0;
}

bool IsSignalCliLauncher(const std::wstring& path) {
  if (path.size() < 4) return false;
  const std::wstring suffix = path.substr(path.size() - 4);
  return _wcsicmp(suffix.c_str(), L".exe") == 0 || IsBatchLauncher(path);
}

bool HasCmdExpansionCharacters(const std::wstring& value) {
  // cmd.exe expands %NAME% before a batch launcher runs, even inside quotes.
  // Reject paths containing '%' rather than letting a path be reinterpreted.
  return value.find(L'%') != std::wstring::npos ||
         value.find(L'\r') != std::wstring::npos ||
         value.find(L'\n') != std::wstring::npos;
}

std::wstring GetSystemCmdPath() {
  std::wstring directory(MAX_PATH + 1, L'\0');
  const UINT length = GetSystemDirectoryW(
      directory.data(), static_cast<UINT>(directory.size()));
  if (length == 0 || length >= directory.size()) return std::wstring();
  directory.resize(length);
  if (!directory.empty() && directory.back() != L'\\')
    directory.push_back(L'\\');
  directory.append(L"cmd.exe");
  return directory;
}

bool IsRegularFile(const std::wstring& path) {
  const DWORD attributes = GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring GetWideEnvironmentVariable(const wchar_t* name) {
  const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
  if (needed == 0) return std::wstring();
  std::wstring result(static_cast<std::size_t>(needed), L'\0');
  const DWORD written = GetEnvironmentVariableW(name, result.data(), needed);
  if (written == 0 || written >= needed) return std::wstring();
  result.resize(written);
  return result;
}

#else

bool SetCloseOnExec(int fd) {
  const int flags = fcntl(fd, F_GETFD);
  return flags >= 0 && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

bool MakePipe(int fds[2]) {
  if (pipe(fds) != 0) return false;
  if (!SetCloseOnExec(fds[0]) || !SetCloseOnExec(fds[1])) {
    const int saved_errno = errno;
    close(fds[0]);
    close(fds[1]);
    errno = saved_errno;
    return false;
  }
  return true;
}

// Prevent a closed child stdin from delivering process-wide SIGPIPE to the
// browser while this thread writes. The mask is restored before returning.
ssize_t WriteWithoutSigpipe(int fd, const void* data, std::size_t size) {
  sigset_t pipe_signal;
  sigset_t previous_mask;
  sigset_t pending_signals;
  sigemptyset(&pipe_signal);
  sigaddset(&pipe_signal, SIGPIPE);
  if (pthread_sigmask(SIG_BLOCK, &pipe_signal, &previous_mask) != 0) {
    return write(fd, data, size);
  }

  bool was_pending = false;
  if (sigpending(&pending_signals) == 0) {
    was_pending = sigismember(&pending_signals, SIGPIPE) == 1;
  }

  const ssize_t written = write(fd, data, size);
  const int write_errno = errno;
  if (written < 0 && write_errno == EPIPE && !was_pending) {
    timespec no_wait{0, 0};
    while (sigtimedwait(&pipe_signal, nullptr, &no_wait) < 0 && errno == EINTR) {
    }
  }
  pthread_sigmask(SIG_SETMASK, &previous_mask, nullptr);
  errno = write_errno;
  return written;
}

bool IsExecutableFile(const std::string& path) {
  struct stat information {};
  return stat(path.c_str(), &information) == 0 && S_ISREG(information.st_mode) &&
         access(path.c_str(), X_OK) == 0;
}

#endif
}  // namespace

struct SignalRpcProcess::State {
  State(LineCallback callback, ExitCallback on_exit)
      : line_callback(std::move(callback)), exit_callback(std::move(on_exit)) {}

  std::atomic<bool> is_running{false};
  std::atomic<bool> stopping{false};
  std::mutex write_mutex;
  LineCallback line_callback;
  ExitCallback exit_callback;
#if defined(_WIN32)
  HANDLE stdin_write = INVALID_HANDLE_VALUE;
  HANDLE stdout_read = INVALID_HANDLE_VALUE;
  HANDLE process = INVALID_HANDLE_VALUE;
  HANDLE job = INVALID_HANDLE_VALUE;
#else
  int stdin_write = -1;
  int stdout_read = -1;
  pid_t process = -1;
#endif
};

SignalRpcProcess::SignalRpcProcess() = default;

SignalRpcProcess::~SignalRpcProcess() { Stop(); }

bool SignalRpcProcess::Start(const std::string& executable,
                             const std::string& data_dir,
                             LineCallback line_callback,
                             ExitCallback exit_callback) {
  Stop();
  if (executable.empty() || !line_callback ||
      executable.find('\0') != std::string::npos ||
      data_dir.find('\0') != std::string::npos) {
    return false;
  }
  std::unique_lock<std::mutex> lifecycle_lock(lifecycle_mutex_);
  if (state_ || reader_thread_.joinable()) return false;

#if defined(_WIN32)
  const std::wstring wide_executable = Utf8ToWide(executable);
  const std::wstring wide_data_dir = Utf8ToWide(data_dir);
  if (wide_executable.empty() || (!data_dir.empty() && wide_data_dir.empty()) ||
      !IsSignalCliLauncher(wide_executable) ||
      !IsRegularFile(wide_executable)) {
    return false;
  }
  const bool batch_launcher = IsBatchLauncher(wide_executable);
  if (batch_launcher &&
      (HasCmdExpansionCharacters(wide_executable) ||
       HasCmdExpansionCharacters(wide_data_dir))) {
    return false;
  }

  SECURITY_ATTRIBUTES security_attributes{};
  security_attributes.nLength = sizeof(security_attributes);
  security_attributes.bInheritHandle = TRUE;

  HANDLE child_stdin_read = INVALID_HANDLE_VALUE;
  HANDLE parent_stdin_write = INVALID_HANDLE_VALUE;
  HANDLE parent_stdout_read = INVALID_HANDLE_VALUE;
  HANDLE child_stdout_write = INVALID_HANDLE_VALUE;
  HANDLE child_stderr = CreateFileW(L"NUL", GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    &security_attributes, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
  if (child_stderr == INVALID_HANDLE_VALUE) return false;

  if (!CreatePipe(&child_stdin_read, &parent_stdin_write,
                  &security_attributes, 0)) {
    CloseHandle(child_stderr);
    return false;
  }
  if (!SetHandleInformation(parent_stdin_write, HANDLE_FLAG_INHERIT, 0)) {
    CloseHandle(child_stdin_read);
    CloseHandle(parent_stdin_write);
    CloseHandle(child_stderr);
    return false;
  }
  if (!CreatePipe(&parent_stdout_read, &child_stdout_write,
                  &security_attributes, 0)) {
    CloseHandle(child_stdin_read);
    CloseHandle(parent_stdin_write);
    CloseHandle(child_stderr);
    return false;
  }
  if (!SetHandleInformation(parent_stdout_read, HANDLE_FLAG_INHERIT, 0)) {
    CloseHandle(child_stdin_read);
    CloseHandle(parent_stdin_write);
    CloseHandle(parent_stdout_read);
    CloseHandle(child_stdout_write);
    CloseHandle(child_stderr);
    return false;
  }

  std::wstring application = wide_executable;
  std::wstring command_line;
  if (batch_launcher) {
    // The upstream JVM package uses signal-cli.bat. A batch file must be
    // launched by cmd.exe; /d disables AutoRun and delayed expansion remains
    // off. The executable and data paths are quoted, and '%' is rejected above.
    application = GetSystemCmdPath();
    if (application.empty()) {
      CloseHandle(child_stdin_read);
      CloseHandle(parent_stdin_write);
      CloseHandle(parent_stdout_read);
      CloseHandle(child_stdout_write);
      CloseHandle(child_stderr);
      return false;
    }
    command_line = QuoteWindowsArgument(application);
    command_line.append(L" /d /s /c \"");
    command_line.append(QuoteWindowsArgument(wide_executable));
    command_line.append(L" --data-dir ");
    command_line.append(QuoteWindowsArgument(wide_data_dir));
    command_line.append(L" jsonRpc\"");
  } else {
    command_line = QuoteWindowsArgument(wide_executable);
    command_line.append(L" --data-dir ");
    command_line.append(QuoteWindowsArgument(wide_data_dir));
    command_line.append(L" jsonRpc");
  }
  std::vector<wchar_t> mutable_command_line(command_line.begin(),
                                             command_line.end());
  mutable_command_line.push_back(L'\0');

  STARTUPINFOW startup_info{};
  startup_info.cb = sizeof(startup_info);
  startup_info.dwFlags = STARTF_USESTDHANDLES;
  startup_info.hStdInput = child_stdin_read;
  startup_info.hStdOutput = child_stdout_write;
  startup_info.hStdError = child_stderr;
  // A direct .exe is itself the complete child process and can be reaped
  // normally. A batch launcher may spawn java.exe, so it must be placed in a
  // kill-on-close job to keep the JVM lifetime tied to ODRYSS.
  HANDLE job = INVALID_HANDLE_VALUE;
  if (batch_launcher) {
    job = CreateJobObjectW(nullptr, nullptr);
    if (job == nullptr) {
      CloseHandle(child_stdin_read);
      CloseHandle(parent_stdin_write);
      CloseHandle(parent_stdout_read);
      CloseHandle(child_stdout_write);
      CloseHandle(child_stderr);
      return false;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION job_limits{};
    job_limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                 &job_limits, sizeof(job_limits))) {
      CloseHandle(job);
      CloseHandle(child_stdin_read);
      CloseHandle(parent_stdin_write);
      CloseHandle(parent_stdout_read);
      CloseHandle(child_stdout_write);
      CloseHandle(child_stderr);
      return false;
    }
  }

  PROCESS_INFORMATION process_info{};
  const BOOL created = CreateProcessW(
      application.c_str(), mutable_command_line.data(), nullptr, nullptr,
      TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr,
      &startup_info, &process_info);

  CloseHandle(child_stdin_read);
  CloseHandle(child_stdout_write);
  CloseHandle(child_stderr);
  if (!created) {
    if (job != INVALID_HANDLE_VALUE) CloseHandle(job);
    CloseHandle(parent_stdin_write);
    CloseHandle(parent_stdout_read);
    return false;
  }
  if ((job != INVALID_HANDLE_VALUE &&
       !AssignProcessToJobObject(job, process_info.hProcess)) ||
      ResumeThread(process_info.hThread) == static_cast<DWORD>(-1)) {
    TerminateProcess(process_info.hProcess, 1);
    WaitForSingleObject(process_info.hProcess, INFINITE);
    CloseHandle(process_info.hThread);
    CloseHandle(process_info.hProcess);
    if (job != INVALID_HANDLE_VALUE) CloseHandle(job);
    CloseHandle(parent_stdin_write);
    CloseHandle(parent_stdout_read);
    return false;
  }
  CloseHandle(process_info.hThread);

  auto state = std::make_shared<State>(std::move(line_callback),
                                       std::move(exit_callback));
  state->stdin_write = parent_stdin_write;
  state->stdout_read = parent_stdout_read;
  state->process = process_info.hProcess;
  state->job = job;
  state->is_running.store(true, std::memory_order_release);
  std::thread reader;
  try {
    reader = std::thread(&SignalRpcProcess::ReaderLoop, state);
  } catch (...) {
    state->is_running.store(false, std::memory_order_release);
    CloseHandle(state->stdin_write);
    CloseHandle(state->stdout_read);
    if (state->job != INVALID_HANDLE_VALUE) {
      TerminateJobObject(state->job, 1);
      CloseHandle(state->job);
      state->job = INVALID_HANDLE_VALUE;
    } else {
      TerminateProcess(state->process, 1);
    }
    WaitForSingleObject(state->process, INFINITE);
    CloseHandle(state->process);
    return false;
  }
  state_ = std::move(state);
  reader_thread_ = std::move(reader);
  return true;
#else
  int child_stdin[2] = {-1, -1};
  int child_stdout[2] = {-1, -1};
  int exec_error[2] = {-1, -1};
  if (!MakePipe(child_stdin) || !MakePipe(child_stdout) ||
      !MakePipe(exec_error)) {
    for (int fd : child_stdin) if (fd >= 0) close(fd);
    for (int fd : child_stdout) if (fd >= 0) close(fd);
    for (int fd : exec_error) if (fd >= 0) close(fd);
    return false;
  }

  const pid_t child = fork();
  if (child < 0) {
    for (int fd : child_stdin) close(fd);
    for (int fd : child_stdout) close(fd);
    for (int fd : exec_error) close(fd);
    return false;
  }
  if (child == 0) {
    close(child_stdin[1]);
    close(child_stdout[0]);
    close(exec_error[0]);
    if (dup2(child_stdin[0], STDIN_FILENO) < 0 ||
        dup2(child_stdout[1], STDOUT_FILENO) < 0) {
      const int child_errno = errno;
      (void)write(exec_error[1], &child_errno, sizeof(child_errno));
      _exit(127);
    }
    const int null_stderr = open("/dev/null", O_WRONLY);
    if (null_stderr < 0 || dup2(null_stderr, STDERR_FILENO) < 0) {
      const int child_errno = errno;
      (void)write(exec_error[1], &child_errno, sizeof(child_errno));
      _exit(127);
    }
    if (null_stderr != STDERR_FILENO) close(null_stderr);
    close(child_stdin[0]);
    close(child_stdout[1]);

    char* const arguments[] = {const_cast<char*>(executable.c_str()),
                               const_cast<char*>("--data-dir"),
                               const_cast<char*>(data_dir.c_str()),
                               const_cast<char*>("jsonRpc"), nullptr};
    execv(executable.c_str(), arguments);
    const int child_errno = errno;
    (void)write(exec_error[1], &child_errno, sizeof(child_errno));
    _exit(127);
  }

  close(child_stdin[0]);
  close(child_stdout[1]);
  close(exec_error[1]);
  int child_errno = 0;
  std::size_t error_bytes = 0;
  while (error_bytes < sizeof(child_errno)) {
    const ssize_t count = read(exec_error[0],
                               reinterpret_cast<char*>(&child_errno) + error_bytes,
                               sizeof(child_errno) - error_bytes);
    if (count == 0) break;
    if (count < 0 && errno == EINTR) continue;
    if (count < 0) {
      child_errno = errno;
      error_bytes = sizeof(child_errno);
      break;
    }
    error_bytes += static_cast<std::size_t>(count);
  }
  close(exec_error[0]);
  if (error_bytes != 0) {
    close(child_stdin[1]);
    close(child_stdout[0]);
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    return false;
  }

  auto state = std::make_shared<State>(std::move(line_callback),
                                       std::move(exit_callback));
  state->stdin_write = child_stdin[1];
  state->stdout_read = child_stdout[0];
  state->process = child;
  state->is_running.store(true, std::memory_order_release);
  std::thread reader;
  try {
    reader = std::thread(&SignalRpcProcess::ReaderLoop, state);
  } catch (...) {
    state->is_running.store(false, std::memory_order_release);
    close(state->stdin_write);
    close(state->stdout_read);
    kill(state->process, SIGKILL);
    int status = 0;
    while (waitpid(state->process, &status, 0) < 0 && errno == EINTR) {
    }
    return false;
  }
  state_ = std::move(state);
  reader_thread_ = std::move(reader);
  return true;
#endif
}

bool SignalRpcProcess::WriteLine(const std::string& line) {
  if (line.size() > kMaxLineBytes || line.find('\n') != std::string::npos ||
      line.find('\r') != std::string::npos ||
      line.find('\0') != std::string::npos) {
    return false;
  }

  std::shared_ptr<State> state;
  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    state = state_;
  }
  if (!state || !state->is_running.load(std::memory_order_acquire) ||
      state->stopping.load(std::memory_order_acquire)) {
    return false;
  }

  std::lock_guard<std::mutex> write_lock(state->write_mutex);
  if (!state->is_running.load(std::memory_order_acquire) ||
      state->stopping.load(std::memory_order_acquire)) {
    return false;
  }

  std::string payload = line;
  payload.push_back('\n');
  std::size_t offset = 0;
  while (offset < payload.size()) {
#if defined(_WIN32)
    DWORD written = 0;
    const DWORD requested = static_cast<DWORD>(std::min<std::size_t>(
        payload.size() - offset, std::numeric_limits<DWORD>::max()));
    if (!WriteFile(state->stdin_write, payload.data() + offset, requested,
                   &written, nullptr) || written == 0) {
      return false;
    }
    offset += written;
#else
    const ssize_t written = WriteWithoutSigpipe(
        state->stdin_write, payload.data() + offset, payload.size() - offset);
    if (written < 0 && errno == EINTR) continue;
    if (written <= 0) return false;
    offset += static_cast<std::size_t>(written);
#endif
  }
  return true;
}

void SignalRpcProcess::Stop() {
  std::shared_ptr<State> state;
  std::thread reader;
  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    state = std::move(state_);
    if (reader_thread_.joinable()) reader = std::move(reader_thread_);
  }
  if (!state && !reader.joinable()) return;

  if (state) {
    state->stopping.store(true, std::memory_order_release);
    state->is_running.store(false, std::memory_order_release);
    {
      std::lock_guard<std::mutex> write_lock(state->write_mutex);
#if defined(_WIN32)
      if (state->stdin_write != INVALID_HANDLE_VALUE) {
        CloseHandle(state->stdin_write);
        state->stdin_write = INVALID_HANDLE_VALUE;
      }
#else
      if (state->stdin_write >= 0) {
        close(state->stdin_write);
        state->stdin_write = -1;
      }
#endif
    }
#if defined(_WIN32)
    if (state->process != INVALID_HANDLE_VALUE) {
      DWORD exit_code = 0;
      if (!GetExitCodeProcess(state->process, &exit_code) ||
          exit_code == STILL_ACTIVE) {
        if (state->job == INVALID_HANDLE_VALUE ||
            !TerminateJobObject(state->job, 1)) {
          // Keep shutdown bounded even if the job API rejects termination.
          TerminateProcess(state->process, 1);
        }
      }
      WaitForSingleObject(state->process, INFINITE);
      CloseHandle(state->process);
      state->process = INVALID_HANDLE_VALUE;
      if (state->job != INVALID_HANDLE_VALUE) {
        CloseHandle(state->job);
        state->job = INVALID_HANDLE_VALUE;
      }
    }
#else
    if (state->process > 0) {
      if (kill(state->process, SIGTERM) == 0 || errno == EPERM) {
        int status = 0;
        bool exited = false;
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(200);
        while (std::chrono::steady_clock::now() < deadline) {
          const pid_t result = waitpid(state->process, &status, WNOHANG);
          if (result == state->process || (result < 0 && errno == ECHILD)) {
            exited = true;
            break;
          }
          if (result < 0 && errno != EINTR) break;
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!exited) {
          kill(state->process, SIGKILL);
          while (waitpid(state->process, &status, 0) < 0 && errno == EINTR) {
          }
        }
      } else if (errno == ESRCH) {
        int status = 0;
        while (waitpid(state->process, &status, 0) < 0 && errno == EINTR) {
        }
      }
      state->process = -1;
    }
#endif
  }

  if (!reader.joinable()) return;
  if (reader.get_id() == std::this_thread::get_id()) {
    // A callback is allowed to call Stop(). Hand the joinable thread to a tiny
    // joiner so the reader's shared state outlives this object if necessary.
    std::thread([owned_reader = std::move(reader)]() mutable {
      if (owned_reader.joinable()) owned_reader.join();
    }).detach();
  } else {
    reader.join();
  }
}

bool SignalRpcProcess::running() const {
  std::shared_ptr<State> state;
  {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    state = state_;
  }
  return state && state->is_running.load(std::memory_order_acquire) &&
         !state->stopping.load(std::memory_order_acquire);
}

void SignalRpcProcess::ReaderLoop(const std::shared_ptr<State>& state) {
  std::array<char, kReadBufferBytes> buffer{};
  std::string line;
  line.reserve(kReadBufferBytes);
  bool discarding_oversized_line = false;
  for (;;) {
#if defined(_WIN32)
    DWORD bytes_read = 0;
    if (!ReadFile(state->stdout_read, buffer.data(),
                  static_cast<DWORD>(buffer.size()), &bytes_read, nullptr) ||
        bytes_read == 0) {
      break;
    }
    const std::size_t count = bytes_read;
#else
    const ssize_t bytes_read = read(state->stdout_read, buffer.data(),
                                    buffer.size());
    if (bytes_read < 0 && errno == EINTR) continue;
    if (bytes_read <= 0) break;
    const std::size_t count = static_cast<std::size_t>(bytes_read);
#endif
    for (std::size_t i = 0; i < count; ++i) {
      const char character = buffer[i];
      if (character == '\n') {
        if (!discarding_oversized_line) {
          if (!line.empty() && line.back() == '\r') line.pop_back();
          try {
            state->line_callback(line);
          } catch (...) {
            // A consumer exception must not terminate the reader thread.
          }
        }
        line.clear();
        discarding_oversized_line = false;
      } else if (!discarding_oversized_line) {
        if (line.size() == kMaxLineBytes) {
          line.clear();
          discarding_oversized_line = true;
        } else {
          line.push_back(character);
        }
      }
    }
  }

#if defined(_WIN32)
  if (state->stdout_read != INVALID_HANDLE_VALUE) {
    CloseHandle(state->stdout_read);
    state->stdout_read = INVALID_HANDLE_VALUE;
  }
#else
  if (state->stdout_read >= 0) {
    close(state->stdout_read);
    state->stdout_read = -1;
  }
#endif
  state->is_running.store(false, std::memory_order_release);
  if (state->exit_callback) {
    try {
      state->exit_callback();
    } catch (...) {
      // Consumer shutdown handling must not terminate the process reader.
    }
  }
}

std::string SignalRpcProcess::FindSignalCliExecutable() {
#if defined(_WIN32)
  const std::wstring explicit_path =
      GetWideEnvironmentVariable(L"ODRYSS_SIGNAL_CLI");
  if (!explicit_path.empty() && IsSignalCliLauncher(explicit_path) &&
      IsRegularFile(explicit_path) &&
      (!IsBatchLauncher(explicit_path) ||
       !HasCmdExpansionCharacters(explicit_path))) {
    return WideToUtf8(explicit_path);
  }

  const std::wstring path = GetWideEnvironmentVariable(L"PATH");
  std::size_t start = 0;
  while (start <= path.size()) {
    const std::size_t separator = path.find(L';', start);
    std::wstring directory = path.substr(
        start, separator == std::wstring::npos ? std::wstring::npos
                                               : separator - start);
    if (directory.size() >= 2 && directory.front() == L'"' &&
        directory.back() == L'"') {
      directory = directory.substr(1, directory.size() - 2);
    }
    if (!directory.empty()) {
      if (directory.back() != L'\\' && directory.back() != L'/') {
        directory.push_back(L'\\');
      }
      const std::wstring exe_candidate = directory + L"signal-cli.exe";
      if (IsRegularFile(exe_candidate)) return WideToUtf8(exe_candidate);
      const std::wstring batch_candidate = directory + L"signal-cli.bat";
      if (IsRegularFile(batch_candidate) &&
          !HasCmdExpansionCharacters(batch_candidate)) {
        return WideToUtf8(batch_candidate);
      }
    }
    if (separator == std::wstring::npos) break;
    start = separator + 1;
  }
  return std::string();
#else
  const char* path_value = std::getenv("PATH");
  if (path_value != nullptr) {
    const std::string path(path_value);
    std::size_t start = 0;
    while (start <= path.size()) {
      const std::size_t separator = path.find(':', start);
      const std::string directory = path.substr(
          start, separator == std::string::npos ? std::string::npos
                                                 : separator - start);
      if (!directory.empty()) {
        const std::string candidate = directory + "/signal-cli";
        if (IsExecutableFile(candidate)) return candidate;
      }
      if (separator == std::string::npos) break;
      start = separator + 1;
    }
  }

  constexpr std::array<const char*, 5> conventional_paths = {
      "/usr/bin/signal-cli", "/usr/local/bin/signal-cli",
      "/bin/signal-cli", "/opt/signal-cli/bin/signal-cli",
      "/snap/bin/signal-cli"};
  for (const char* candidate : conventional_paths) {
    if (IsExecutableFile(candidate)) return candidate;
  }
  return std::string();
#endif
}

bool SignalRpcProcess::IsExecutablePath(const std::string& path) {
  if (path.empty() || path.find('\0') != std::string::npos) return false;
#if defined(_WIN32)
  const std::wstring wide_path = Utf8ToWide(path);
  return !wide_path.empty() && IsSignalCliLauncher(wide_path) &&
         IsRegularFile(wide_path) &&
         (!IsBatchLauncher(wide_path) ||
          !HasCmdExpansionCharacters(wide_path));
#else
  return IsExecutableFile(path);
#endif
}
