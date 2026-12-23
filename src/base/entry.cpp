#include "base/entry.hpp"

#include <gml/mod.hpp>

namespace cvap::entry::detail {

void log_failure(const char* what, const char* message) noexcept {
  gml::mod::host().error("{}: {}", what, message);
}

}  // namespace cvap::entry::detail
