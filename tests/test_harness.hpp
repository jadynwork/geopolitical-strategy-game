#pragma once

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

namespace gsg::test {

struct TestCase {
  const char* name;
  void (*fn)();
};

inline std::vector<TestCase>& registry() {
  static std::vector<TestCase> cases;
  return cases;
}

struct Registrar {
  Registrar(const char* name, void (*fn)()) { registry().push_back(TestCase{name, fn}); }
};

class AssertionFailure : public std::exception {
public:
  explicit AssertionFailure(std::string message) : message_(std::move(message)) {}
  [[nodiscard]] const char* what() const noexcept override { return message_.c_str(); }

private:
  std::string message_;
};

inline void expect(bool condition, const char* expr, const char* file, int line) {
  if (!condition) {
    throw AssertionFailure(std::string(file) + ":" + std::to_string(line) +
                           ": expectation failed: " + expr);
  }
}

/// GSG_TEST_FILTER=substring runs only tests whose name contains it, and
/// GSG_TEST_SKIP=substring leaves out tests whose name contains it.
inline int run_all() {
  int failed = 0;
  std::size_t ran = 0;
  const char* filter = std::getenv("GSG_TEST_FILTER");
  const char* skip = std::getenv("GSG_TEST_SKIP");
  for (const auto& test : registry()) {
    const std::string name = test.name;
    if (filter != nullptr && *filter != '\0' && name.find(filter) == std::string::npos) {
      continue;
    }
    if (skip != nullptr && *skip != '\0' && name.find(skip) != std::string::npos) {
      continue;
    }
    ++ran;
    try {
      test.fn();
      std::cout << "[PASS] " << test.name << '\n';
    } catch (const std::exception& ex) {
      ++failed;
      std::cout << "[FAIL] " << test.name << " — " << ex.what() << '\n';
    } catch (...) {
      ++failed;
      std::cout << "[FAIL] " << test.name << " — unknown exception\n";
    }
  }
  std::cout << ran - static_cast<std::size_t>(failed) << " passed, " << failed
            << " failed\n";
  return failed == 0 ? 0 : 1;
}

} // namespace gsg::test

#define GSG_TEST(name)                                                                 \
  static void name();                                                                  \
  static ::gsg::test::Registrar name##_registrar{#name, &name};                        \
  static void name()

// Variadic so expressions with commas (e.g. CalendarDate{y, m, d}) work.
#define GSG_EXPECT(...) \
  ::gsg::test::expect(static_cast<bool>(__VA_ARGS__), #__VA_ARGS__, __FILE__, __LINE__)
