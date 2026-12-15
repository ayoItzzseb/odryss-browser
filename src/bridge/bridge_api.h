// ODRYSS - Bridge API dispatch: every method callable from the internal UI
// surfaces. Replies are JSON strings; failures use {"error":"..."} text.
#ifndef ODRYSS_BRIDGE_BRIDGE_API_H_
#define ODRYSS_BRIDGE_BRIDGE_API_H_

#include <functional>
#include <memory>
#include <string>

#include "cef/client_handler.h"

namespace odr {

namespace json {
class Value;
using ValuePtr = std::shared_ptr<Value>;
}  // namespace json

class BridgeApi {
 public:
  using ReplyFn = std::function<void(bool ok, const std::string& json)>;

  /// Dispatches one bridge call. |params| may be null. Replies via |reply|
  /// either synchronously or later (async operations).
  ///
  /// |source_window| is the window that owns the calling chrome surface.
  /// Window-scoped methods (window.beginDrag, window.minimize, ...) act on it;
  /// null (content browsers) falls back to the most recently created window.
  static void Dispatch(ClientHandler::Role role, MainWindow* source_window,
                       const std::string& method, json::ValuePtr params,
                       ReplyFn reply);
};

}  // namespace odr

#endif  // ODRYSS_BRIDGE_BRIDGE_API_H_
