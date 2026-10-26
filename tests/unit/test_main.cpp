#include "test_main.h"

int main() {
  int failed_cases = 0;
  for (const auto &c : test::registry()) {
    const int before = test::failures();
    c.fn();
    const bool ok = test::failures() == before;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", c.name);
    if (!ok)
      failed_cases++;
  }
  std::printf("\n%zu tests, %d failed, %d failed checks\n", test::registry().size(), failed_cases,
              test::failures());
  return failed_cases == 0 ? 0 : 1;
}
