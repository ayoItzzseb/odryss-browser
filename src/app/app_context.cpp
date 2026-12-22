// ODRYSS - Application context implementation.
#include "app/app_context.h"

#include <ctime>
#include <mutex>

#include "bookmarks/bookmark_service.h"
#include "cef/window_manager.h"
#include "downloads/download_manager.h"
#include "extensions/extension_manager.h"
#include "history/history_service.h"
#include "messaging/signal_service.h"
#include "navigation/url_utils.h"
#include "platform/paths.h"
#include "privacy/permissions_service.h"
#include "privacy/privacy_engine.h"
#include "settings/settings_service.h"
#include "storage/database.h"
#include "update/update_service.h"
#include "util/http_server.h"
#include "util/log.h"
#include "util/strings.h"

namespace odr {

namespace {
int64_t NowMs() { return static_cast<int64_t>(std::time(nullptr)) * 1000; }
}  // namespace

AppContext* AppContext::instance_ = nullptr;

void BridgeEvents::SetSink(Sink sink) {
  std::lock_guard<std::mutex> lock(mutex_);
  sink_ = std::move(sink);
}

void BridgeEvents::Notify(const std::string& name,
                          const std::string& json_payload) {
  // Compose: {"event":"name","data":<json_payload>}
  // json_payload is already valid JSON produced by our serializer.
  std::string payload = "{\"event\":\"" + name + "\",\"data\":" +
                        (json_payload.empty() ? "null" : json_payload) + "}";
  std::lock_guard<std::mutex> lock(mutex_);
  if (sink_) sink_(payload);
}

bool AppContext::Create() {
  if (instance_) return true;
  auto ctx = std::unique_ptr<AppContext>(new AppContext());
  ctx->version_ = ODRYSS_VERSION;

  std::string user_dir = GetUserDir();
  if (!CreateDirRecursive(user_dir) || !CreateDirRecursive(GetProfileDir()) ||
      !CreateDirRecursive(GetLogsDir()) || !CreateDirRecursive(GetExtensionsDir()) ||
      !CreateDirRecursive(GetFaviconsDir())) {
    ODRLOG_ERROR("app: cannot create profile directories under user dir");
    return false;
  }

  ctx->db_ = std::make_unique<Database>();
  std::string db_path = PathJoin(user_dir, "odryss.db");
  if (!ctx->db_->Open(db_path)) {
    ODRLOG_ERROR("app: cannot open database: %s",
                 ctx->db_->last_error().c_str());
    return false;
  }
  if (!ctx->db_->Migrate()) {
    ODRLOG_ERROR("app: database migration failed: %s",
                 ctx->db_->last_error().c_str());
    return false;
  }

  ctx->settings_ = std::make_unique<SettingsService>(ctx->db_.get());
  ctx->bookmarks_ = std::make_unique<BookmarkService>(ctx->db_.get());
  ctx->history_ = std::make_unique<HistoryService>(ctx->db_.get());
  ctx->permissions_ = std::make_unique<PermissionsService>(ctx->db_.get());
  ctx->downloads_ = std::make_unique<DownloadManager>(ctx->db_.get(),
                                                      ctx->settings_.get());
  ctx->privacy_ = std::make_unique<PrivacyEngine>(ctx->db_.get(),
                                                  ctx->settings_.get());
  ctx->extensions_ = std::make_unique<ExtensionManager>(ctx->db_.get(),
                                                        ctx->settings_.get());
  // Populate --load-extension before CefInitialize invokes the app callback.
  ctx->extensions_->ScanAndLoad();
  // Update service: needs settings (channel/auto flags) and the event sink.
  // Created after settings_, destroyed before it (see Destroy).
  ctx->updates_ = std::make_unique<update::UpdateService>(ctx->settings_.get(),
                                                          &ctx->events_);
  ctx->window_manager_ = std::make_unique<WindowManager>();
  ctx->signal_ = std::make_unique<SignalService>(ctx->settings_.get(),
                                                  GetProfileDir());

  // Embedded UI server (the Chrome bootstrap does not render custom-scheme
  // responses as HTML, so internal pages live on http://127.0.0.1:<port>).
  ctx->http_server_ = std::make_unique<HttpServer>();
  if (!ctx->http_server_->Start(GetUiDir(), GetFaviconsDir())) {
    ODRLOG_ERROR("app: cannot start the embedded UI server");
    return false;
  }

  instance_ = ctx.release();
  return true;
}

void AppContext::Destroy() {
  if (!instance_) return;
  // Destroy order: CEF surfaces first, then services, then db last.
  // The update service is stopped before settings (its worker thread reads
  // settings) and before the window manager (it may notify the UI).
  instance_->window_manager_.reset();
  instance_->signal_.reset();
  instance_->updates_.reset();
  instance_->extensions_.reset();
  instance_->privacy_.reset();
  instance_->downloads_.reset();
  instance_->history_.reset();
  instance_->bookmarks_.reset();
  instance_->permissions_.reset();
  instance_->settings_.reset();
  instance_->db_.reset();
  instance_->http_server_.reset();
  delete instance_;
  instance_ = nullptr;
}

AppContext* AppContext::TryInstance() {
  return instance_;
}

AppContext& AppContext::instance() {
  return *instance_;
}

std::string AppContext::ui_dir() const { return GetUiDir(); }
std::string AppContext::filters_dir() const { return GetFiltersDir(); }
std::string AppContext::profile_dir() const { return GetProfileDir(); }
std::string AppContext::extensions_dir() const { return GetExtensionsDir(); }
std::string AppContext::favicons_dir() const { return GetFaviconsDir(); }

std::string AppContext::ui_base_url() const {
  return http_server_ ? http_server_->base_url() : std::string();
}

std::string AppContext::InternalPageUrl(const std::string& page) const {
  return ui_base_url() + "/" + page + "/index.html";
}

bool AppContext::IsInternalUiUrl(const std::string& url) const {
  if (StartsWith(AsciiLower(url), "odrss://")) return true;
  std::string base = ui_base_url();
  return !base.empty() && StartsWith(url, base + "/");
}

std::string AppContext::ResolveLoadUrl(const std::string& url) const {
  return OdryssUrlToLoopbackUrl(ui_base_url(), url);
}

std::string AppContext::CanonicalTabUrl(const std::string& url) const {
  return LoopbackUrlToOdryssUrl(ui_base_url(), url);
}

void AppContext::LoadBackgroundData() {
  int64_t t0 = NowMs();
  // Filter lists (parse ~100k lines; background thread).
  size_t rules = privacy_->LoadBuiltInFilters(filters_dir());
  ODRLOG_INFO("app: privacy engine loaded %zu rules", rules);
  // History retention.
  int64_t days = settings_->GetInt(SettingsService::kHistoryRetentionDays, 90);
  history_->ApplyRetention(days);
  int64_t t1 = NowMs();
  ODRLOG_INFO("app: background data loaded in %lld ms",
              static_cast<long long>(t1 - t0));
}

}  // namespace odr
