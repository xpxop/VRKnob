// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/vrconfig.h"

#include "text_util.h"

#include <format>
#include <sstream>

namespace vrknob {

bool parse_vrconfig(std::string_view text, VrConfig& out, std::vector<std::string>& warnings) {
    std::istringstream in{std::string(text)};
    std::string line;
    int n = 0;
    bool header = false;
    VrManipHint* open = nullptr;
    bool in_teleport = false;
    while (std::getline(in, line)) {
        ++n;
        if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
        std::istringstream ls(line);
        std::vector<std::string> t;
        for (std::string w; ls >> w;) t.push_back(w);
        if (t.empty()) continue;
        if (t[0] == "VRCONFIG") {
            header = true;
        } else if (t[0] == "BEGIN_MANIP") {
            if (open) warnings.push_back(std::format("vrconfig line {}: BEGIN_MANIP inside BEGIN_MANIP", n));
            out.manips.emplace_back();
            open = &out.manips.back();
            open->line = n;
            for (std::size_t i = 1; i < t.size(); ++i) open->signature += (i > 1 ? " " : "") + t[i];
        } else if (t[0] == "END_MANIP") {
            open = nullptr;
        } else if (t[0] == "HOLD_MANIP" && open) {
            open->hold = true;
        } else if (t[0] == "DEG_PER_ACTION" && open && t.size() > 1) {
            bool lenient = false;
            open->deg_per_action = detail::parse_double_lenient(t[1], lenient);
        } else if (t[0] == "YOKE_MANIP_TRANSLATE" && open) {
            open->yoke_translate = true;
        } else if (t[0] == "BEGIN_TELEPORT_HOTSPOT") {
            in_teleport = true;
            ++out.teleport_hotspots;
        } else if (t[0] == "END_TELEPORT_HOTSPOT") {
            in_teleport = false;
        }
    }
    if (open) warnings.emplace_back("vrconfig: BEGIN_MANIP without END_MANIP");
    (void)in_teleport;
    return header;
}

} // namespace vrknob
