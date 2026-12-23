#include "test_harness.hpp"

#include <cstdlib>

namespace {

// ctest sets GSG_DATA_ROOT for the tests. When the binary is run on its own
// (from an IDE or a shell in another directory), fall back to the repository
// data/ folder baked in at configure time, so data-backed tests still find
// their files. An explicit GSG_DATA_ROOT always wins; an empty one counts as
// unset (the tests would otherwise look in world/ under the current folder).
void default_data_root() {
#ifdef GSG_DEFAULT_DATA_ROOT
  const char* existing = std::getenv("GSG_DATA_ROOT");
  if (existing != nullptr && existing[0] != '\0') {
    return;
  }
#if defined(_WIN32)
  _putenv_s("GSG_DATA_ROOT", GSG_DEFAULT_DATA_ROOT);
#else
  setenv("GSG_DATA_ROOT", GSG_DEFAULT_DATA_ROOT, 1);
#endif
#endif
}

} // namespace

int main() {
  default_data_root();
  return gsg::test::run_all();
}
