// ODRYSS - Tiny unit test runner (assert-based, exit code signaling).
#ifndef ODRYSS_TESTS_UNIT_TEST_MAIN_H_
#define ODRYSS_TESTS_UNIT_TEST_MAIN_H_

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace odr {
namespace test {

struct TestCase {
  std::string name;
  std::function<void()> fn;
};

inline std::vector<TestCase>& Registry() {
  static std::vector<TestCase> registry;
  return registry;
}

inline bool& CurrentFailed() {
  static bool failed = false;
  return failed;
}

inline int RunAll() {
  int passed = 0;
  int failed = 0;
  for (const auto& tc : Registry()) {
    CurrentFailed() = false;
    tc.fn();
    if (CurrentFailed()) {
      std::fprintf(stderr, "FAIL %s\n", tc.name.c_str());
      ++failed;
    } else {
      std::fprintf(stdout, "ok   %s\n", tc.name.c_str());
      ++passed;
    }
  }
  std::fprintf(stdout, "%d passed, %d failed\n", passed, failed);
  return failed == 0 ? 0 : 1;
}

}  // namespace test
}  // namespace odr

#define ODR_TEST(name)                                                     \
  static void odr_test_##name();                                           \
  static const bool odr_test_registered_##name = [] {                      \
    ::odr::test::Registry().push_back({#name, odr_test_##name});           \
    return true;                                                           \
  }();                                                                     \
  static void odr_test_##name()

#define ODR_EXPECT(cond)                                                   \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "  expect failed: %s (%s:%d)\n", #cond,         \
                   __FILE__, __LINE__);                                    \
      ::odr::test::CurrentFailed() = true;                                \
    }                                                                      \
  } while (0)

#endif  // ODRYSS_TESTS_UNIT_TEST_MAIN_H_
