#include "log.h"

#include <XPLMUtilities.h>

#include <string>

namespace vrknob::xp {

void log_line(std::string_view msg) {
    std::string line;
    line.reserve(msg.size() + 10);
    line.append("VRKnob: ").append(msg).push_back('\n');
    XPLMDebugString(line.c_str());
}

} // namespace vrknob::xp
