// ODRYSS - Signal child-process framing and failure-path tests.
#include "messaging/signal_rpc_process.h"

#include <chrono>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <string>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "tests/unit/test_main.h"

namespace odr {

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

}  // namespace odr
