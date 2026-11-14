#pragma once

#include <format>
#include <string_view>

namespace vrknob::xp {

/// Writes one line "VRKnob: <msg>\n" to X-Plane's Log.txt.
void log_line(std::string_view msg);

template <class... Args>
void log(std::format_string<Args...> fmt, Args&&... args) {
    log_line(std::format(fmt, std::forward<Args>(args)...));
}

} // namespace vrknob::xp
