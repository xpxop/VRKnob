// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once

#include <format>
#include <string>
#include <string_view>

namespace vrknob::xp {

/// "1.0.0 (4b03037)": version plus the git commit of the build ("-dirty" = uncommitted changes).
std::string full_version();

/// Writes one line "VRKnob: <msg>\n" to X-Plane's Log.txt.
void log_line(std::string_view msg);

template <class... Args>
void log(std::format_string<Args...> fmt, Args&&... args) {
    log_line(std::format(fmt, std::forward<Args>(args)...));
}

} // namespace vrknob::xp
