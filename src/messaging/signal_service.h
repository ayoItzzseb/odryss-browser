// ODRYSS - Signal integration service using signal-cli JSON-RPC stdio.
#ifndef ODRYSS_MESSAGING_SIGNAL_SERVICE_H_
#define ODRYSS_MESSAGING_SIGNAL_SERVICE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "messaging/signal_rpc_process.h"
#include "util/json.h"

namespace odr {

class SettingsService;

class SignalService {
 public:
  using Reply = std::function<void(bool, const std::string&)>;

  SignalService(SettingsService* settings, std::string profile_dir);
  ~SignalService();

  SignalService(const SignalService&) = delete;
  SignalService& operator=(const SignalService&) = delete;

  bool Start();
  void Stop();
  bool running() const;
  bool available() const;

  /// Send one allowlisted JSON-RPC command and asynchronously return its result.
  bool Request(const std::string& method, json::ValuePtr params, Reply reply);

  /// Drain a bounded batch of received text-only messages for the internal UI.
  json::ValuePtr TakeMessages(std::size_t limit);

 private:
  void OnLine(const std::string& line);
  void OnProcessExit();
  void OnReceive(const json::ValuePtr& params);

  SettingsService* settings_;
  std::string data_dir_;
  // Serialize Start/Stop while keeping callbacks free to acquire mutex_.
  std::mutex lifecycle_mutex_;
  mutable std::mutex mutex_;
  std::unique_ptr<SignalRpcProcess> process_;
  std::map<int64_t, Reply> pending_;
  std::vector<json::ValuePtr> messages_;
  int64_t next_id_ = 1;
};

}  // namespace odr

#endif  // ODRYSS_MESSAGING_SIGNAL_SERVICE_H_
