// ODRYSS - Unit test entry point.
#include <string>

#include "tests/unit/test_main.h"

int main(int argc, char** argv) {
  // SignalRpcProcess launches the test executable itself for a deterministic
  // child-exit regression test. Do not recursively run the parent test suite.
  if (argc == 4 && std::string(argv[1]) == "--data-dir" &&
      std::string(argv[3]) == "jsonRpc") {
    return 0;
  }
  return ::odr::test::RunAll();
}
