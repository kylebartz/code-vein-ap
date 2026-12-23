// A host for the tests: what the mod logs goes into a list the test can read
// (gml::mod::host() is this host in every test program).
#pragma once

#include <string>
#include <vector>

namespace cvap::test {

// The lines logged since the last clear, as "info: …" or "error: …".
std::vector<std::string>& logged();

// Puts the fake host in place (main does, before any test) and forgets the log.
void use_fake_host();

}  // namespace cvap::test
