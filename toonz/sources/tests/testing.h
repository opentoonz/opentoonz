#pragma once

#ifndef TESTS_TESTING_H
#define TESTS_TESTING_H

// A minimal check harness for the unit tests: CHECK records a failure and
// carries on, testResult() reports them as the exit code ctest reads.

#include <cstdio>

namespace testing {

inline int &failures() {
  static int count = 0;
  return count;
}

inline int testResult(const char *suite) {
  if (failures()) {
    std::printf("%d check(s) failed\n", failures());
    return 1;
  }
  std::printf("all %s tests passed\n", suite);
  return 0;
}

}  // namespace testing

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      ++testing::failures();                                                   \
      std::printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond);     \
    }                                                                          \
  } while (0)

#endif  // TESTS_TESTING_H
