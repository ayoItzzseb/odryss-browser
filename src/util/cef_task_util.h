// ODRYSS - Post std::function work onto CEF threads.
#ifndef ODRYSS_UTIL_CEF_TASK_UTIL_H_
#define ODRYSS_UTIL_CEF_TASK_UTIL_H_

#include <functional>

#include "include/cef_task.h"

namespace odr {

class TaskLambda : public CefTask {
 public:
  explicit TaskLambda(std::function<void()> fn) : fn_(std::move(fn)) {}

  void Execute() override {
    if (fn_) fn_();
  }

 private:
  std::function<void()> fn_;
  IMPLEMENT_REFCOUNTING(TaskLambda);
};

inline bool PostToUIThread(std::function<void()> fn) {
  return CefPostTask(TID_UI, CefRefPtr<TaskLambda>(new TaskLambda(std::move(fn))));
}

inline bool PostToUIThreadDelayed(std::function<void()> fn, int64_t delay_ms) {
  return CefPostDelayedTask(
      TID_UI, CefRefPtr<TaskLambda>(new TaskLambda(std::move(fn))), delay_ms);
}

}  // namespace odr

#endif  // ODRYSS_UTIL_CEF_TASK_UTIL_H_
