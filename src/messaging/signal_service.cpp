// ODRYSS - Signal service implementation.
#include "messaging/signal_service.h"

#include <algorithm>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include "platform/paths.h"
#include "settings/settings_service.h"
#include "util/strings.h"

namespace odr {
namespace {

constexpr std::size_t kMaxQueuedMessages = 1000;
constexpr std::size_t kMaxMessageText = 16 * 1024;

bool IsSupportedMethod(const std::string& method) {
  return method == "startLink" || method == "finishLink" ||
         method == "listAccounts" || method == "listContacts" ||
         method == "listGroups" || method == "send";
}

std::string BoundedString(const json::ValuePtr& value, std::size_t limit) {
  if (!value || !value->IsString()) return {};
  std::string text = value->AsString();
  if (text.size() > limit) text.resize(limit);
  return text;
}

}  // namespace

SignalService::SignalService(SettingsService* settings, std::string profile_dir)
    : settings_(settings),
      data_dir_(PathJoin(profile_dir, "apps/signal-cli")) {}

SignalService::~SignalService() { Stop(); }

bool SignalService::Start() {
  // A stale process can have its reader thread inside OnProcessExit(). Never
  // destroy/join that process while holding mutex_, or the callback cannot
  // finish. Serialize lifecycle changes separately from message state.
  std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
  std::unique_ptr<SignalRpcProcess> stale_process;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (process_ && process_->running()) return true;
    stale_process = std::move(process_);
  }
  if (stale_process) stale_process->Stop();
  if (!CreateDirRecursive(data_dir_)) return false;
#if !defined(_WIN32)
  if (chmod(data_dir_.c_str(), S_IRWXU) != 0) return false;
#endif
  std::string executable = settings_
      ? settings_->GetString(SettingsService::kSignalCliPath, "")
      : std::string();
  if (executable.empty()) executable = SignalRpcProcess::FindSignalCliExecutable();
  if (executable.empty()) return false;

  auto process = std::make_unique<SignalRpcProcess>();
  if (!process->Start(executable, data_dir_,
                      [this](const std::string& line) { OnLine(line); },
                      [this] { OnProcessExit(); })) {
    return false;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    process_ = std::move(process);
  }
  return true;
}

void SignalService::Stop() {
  std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
  std::unique_ptr<SignalRpcProcess> process;
  std::map<int64_t, Reply> pending;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    process = std::move(process_);
    pending.swap(pending_);
    messages_.clear();
  }
  if (process) process->Stop();
  for (auto& entry : pending) {
    try {
      entry.second(false, "{\"error\":\"signal-cli process stopped\"}");
    } catch (...) {
    }
  }
}

bool SignalService::running() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return process_ && process_->running();
}

bool SignalService::available() const {
  if (settings_) {
    const std::string configured =
        settings_->GetString(SettingsService::kSignalCliPath, "");
    if (!configured.empty()) {
      return SignalRpcProcess::IsExecutablePath(configured);
    }
  }
  return !SignalRpcProcess::FindSignalCliExecutable().empty();
}

bool SignalService::Request(const std::string& method, json::ValuePtr params,
                            Reply reply) {
  if (!IsSupportedMethod(method) || !reply) return false;
  if (!params || !params->IsObject()) params = json::Value::Object();

  std::lock_guard<std::mutex> lock(mutex_);
  if (!process_ || !process_->running()) return false;
  const int64_t id = next_id_++;
  auto request = json::Value::Object();
  request->Set("jsonrpc", json::MakeString("2.0"));
  request->Set("method", json::MakeString(method));
  request->Set("params", params);
  request->Set("id", json::MakeInt(id));
  pending_[id] = std::move(reply);
  if (!process_->WriteLine(request->Serialize())) {
    pending_.erase(id);
    return false;
  }
  return true;
}

json::ValuePtr SignalService::TakeMessages(std::size_t limit) {
  limit = std::min<std::size_t>(limit, 100);
  auto result = json::Value::Array();
  std::lock_guard<std::mutex> lock(mutex_);
  const std::size_t count = std::min(limit, messages_.size());
  for (std::size_t i = 0; i < count; ++i) result->Push(messages_[i]);
  messages_.erase(messages_.begin(), messages_.begin() + count);
  return result;
}

void SignalService::OnLine(const std::string& line) {
  auto message = json::Value::Parse(line);
  if (!message || !message->IsObject()) return;
  const std::string method = message->Get("method")->AsString("");
  if (method == "receive") {
    OnReceive(message->Get("params"));
    return;
  }
  const auto id_value = message->Get("id");
  if (!id_value || !id_value->IsNumber()) return;
  const int64_t id = id_value->AsInt(-1);
  Reply callback;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto found = pending_.find(id);
    if (found == pending_.end()) return;
    callback = std::move(found->second);
    pending_.erase(found);
  }
  if (message->Has("error")) {
    callback(false, "{\"error\":\"signal-cli request failed\"}");
    return;
  }
  const auto result = message->Get("result");
  callback(true, result ? result->Serialize() : "null");
}

void SignalService::OnProcessExit() {
  std::map<int64_t, Reply> pending;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    pending.swap(pending_);
    messages_.clear();
  }
  for (auto& entry : pending) {
    try {
      entry.second(false, "{\"error\":\"signal-cli process exited\"}");
    } catch (...) {
    }
  }
}

void SignalService::OnReceive(const json::ValuePtr& params) {
  if (!params || !params->IsObject()) return;
  const auto envelope = params->Get("envelope");
  if (!envelope || !envelope->IsObject()) return;
  const auto data = envelope->Get("dataMessage");
  if (!data || !data->IsObject()) return;

  const std::string text = BoundedString(data->Get("message"), kMaxMessageText);
  const auto attachments = data->Get("attachments");
  const bool has_attachments =
      attachments && attachments->IsArray() && attachments->Size() > 0;
  // Attachment-only messages are still meaningful events. Preserve them as
  // placeholders instead of silently dropping the conversation event.
  if (text.empty() && !has_attachments) return;
  const auto group = data->Get("groupInfo");
  auto item = json::Value::Object();
  item->Set("sender", json::MakeString(BoundedString(
                            envelope->Get("sourceName"), 256)));
  if (item->Get("sender")->AsString().empty()) {
    item->Set("sender", json::MakeString(BoundedString(
                              envelope->Get("source"), 256)));
  }
  item->Set("text", json::MakeString(text));
  item->Set("timestamp", json::MakeInt(
                              envelope->Get("timestamp")->AsInt(0)));
  item->Set("groupId", json::MakeString(
                            group && group->IsObject()
                                ? BoundedString(group->Get("groupId"), 512)
                                : std::string()));
  item->Set("hasAttachments", json::MakeBool(has_attachments));
  std::lock_guard<std::mutex> lock(mutex_);
  if (messages_.size() >= kMaxQueuedMessages) messages_.erase(messages_.begin());
  messages_.push_back(std::move(item));
}

}  // namespace odr
