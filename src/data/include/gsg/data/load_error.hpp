#pragma once

#include <string>

namespace gsg::data {

/// Parse / validation failure with source location.
struct LoadError {
  std::string file;     ///< Path as passed to the loader
  int line = 0;         ///< 1-based line, or 0 if not line-specific
  std::string message;  ///< Human-readable description
};

inline std::string format_error(const LoadError& err) {
  if (err.line > 0) {
    return err.file + ":" + std::to_string(err.line) + ": " + err.message;
  }
  return err.file + ": " + err.message;
}

}  // namespace gsg::data
