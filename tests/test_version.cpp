// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/version.h"

#include <doctest/doctest.h>

#include <string>

TEST_CASE("version string matches the version macros") {
    const std::string expected = std::to_string(VRKNOB_VERSION_MAJOR) + "." +
                                 std::to_string(VRKNOB_VERSION_MINOR) + "." +
                                 std::to_string(VRKNOB_VERSION_PATCH);
    CHECK(vrknob::version_string() == expected);
}
