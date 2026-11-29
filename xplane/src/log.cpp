// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "log.h"
#include "vrknob/version.h"
#include "vrknob_git.h"

#include <XPLMUtilities.h>

#include <string>

namespace vrknob::xp {

void log_line(std::string_view msg) {
    std::string line;
    line.reserve(msg.size() + 10);
    line.append("VRKnob: ").append(msg).push_back('\n');
    XPLMDebugString(line.c_str());
}

std::string full_version() {
    const std::string git = VRKNOB_GIT_DESCRIBE;
    return std::string(version_string()) + (git.empty() ? "" : " (" + git + ")");
}

} // namespace vrknob::xp
