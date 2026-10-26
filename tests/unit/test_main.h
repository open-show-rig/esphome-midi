#pragma once

// Minimal self-contained test runner: TEST(name) { CHECK(...); CHECK_EQ(a, b); }

#include <cstdio>
#include <vector>

namespace test {

struct Case {
  const char *name;
  void (*fn)();
};

inline std::vector<Case> &registry() {
  static std::vector<Case> cases;
  return cases;
}

inline int &failures() {
  static int count = 0;
  return count;
}

struct Register {
  Register(const char *name, void (*fn)()) { registry().push_back({name, fn}); }
};

inline void fail(const char *file, int line, const char *expr) {
  std::printf("  FAIL %s:%d: %s\n", file, line, expr);
  failures()++;
}

}  // namespace test

#define TEST(name) \
  static void test_##name(); \
  static test::Register register_##name(#name, test_##name); \
  static void test_##name()

#define CHECK(expr) \
  do { \
    if (!(expr)) \
      test::fail(__FILE__, __LINE__, #expr); \
  } while (0)

#define CHECK_EQ(a, b) \
  do { \
    const long long va_ = static_cast<long long>(a); \
    const long long vb_ = static_cast<long long>(b); \
    if (va_ != vb_) { \
      std::printf("  FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, va_, vb_); \
      test::failures()++; \
    } \
  } while (0)
