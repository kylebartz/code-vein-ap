// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A host for the tests: what the mod logs goes into a list the test can read
// (gml::mod::CurrentHost() is this host in every test program).
#ifndef TESTS_SUPPORT_FAKE_HOST_H_
#define TESTS_SUPPORT_FAKE_HOST_H_

#include <string>
#include <vector>

namespace cvap::test {

// The lines logged since the last clear, as "info: …" or "error: …".
std::vector<std::string>& Logged();

// Puts the fake host in place (main does, before any test) and forgets the log.
void UseFakeHost();

}  // namespace cvap::test

#endif  // TESTS_SUPPORT_FAKE_HOST_H_
