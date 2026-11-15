#include "vrknob/profile.h"

#include <nlohmann/json.hpp>

#include <format>

namespace vrknob {

using nlohmann::json;

std::string manip_signature(const Manipulator& m) {
    std::string s = m.type_name;
    for (const auto& c : m.commands) s += " " + c;
    for (const auto& d : m.datarefs)
        if (!d.empty()) s += " " + d.to_string();
    return s;
}

namespace {

std::optional<double> number(const json& j, const char* key) {
    if (!j.contains(key) || !j[key].is_number()) return std::nullopt;
    return j[key].get<double>();
}

bool parse_binding(const json& j, InputBinding& b, std::string& err) {
    if (j.is_string()) {
        const auto s = j.get<std::string>();
        if (s == "default") b.kind = InputBinding::Kind::Default;
        else if (s == "none") b.kind = InputBinding::Kind::None;
        else {
            err = "unknown binding \"" + s + "\" (use \"default\", \"none\" or an object)";
            return false;
        }
        return true;
    }
    if (!j.is_object()) {
        err = "binding must be a string or an object";
        return false;
    }
    if (j.contains("command")) {
        if (!j["command"].is_string()) return err = "\"command\" must be a string", false;
        b.kind = InputBinding::Kind::Command;
        b.command = j["command"].get<std::string>();
        return true;
    }
    if (j.contains("flip")) {
        if (!j["flip"].is_string()) return err = "\"flip\" must be a dataref name", false;
        b.kind = InputBinding::Kind::Flip;
        b.dataref = DataRef::parse(j["flip"].get<std::string>());
        return true;
    }
    if (!j.contains("dataref") || !j["dataref"].is_string())
        return err = "binding needs \"command\", \"flip\" or \"dataref\"", false;
    b.dataref = DataRef::parse(j["dataref"].get<std::string>());
    if (auto v = number(j, "add")) {
        b.kind = InputBinding::Kind::Add;
        b.value = *v;
        b.min = number(j, "min");
        b.max = number(j, "max");
        b.wrap = j.value("wrap", false);
        if (b.wrap && (!b.min || !b.max)) return err = "\"wrap\" needs \"min\" and \"max\"", false;
        return true;
    }
    if (auto v = number(j, "set")) {
        b.kind = InputBinding::Kind::Set;
        b.value = *v;
        return true;
    }
    if (j.contains("toggle")) {
        const auto& t = j["toggle"];
        if (!t.is_array() || t.size() != 2 || !t[0].is_number() || !t[1].is_number())
            return err = "\"toggle\" must be [v1, v2]", false;
        b.kind = InputBinding::Kind::Toggle;
        b.v1 = t[0].get<double>();
        b.v2 = t[1].get<double>();
        return true;
    }
    err = "dataref binding needs \"add\", \"set\" or \"toggle\"";
    return false;
}

} // namespace

static std::optional<double>* encoder_field(ControlConfig& c, std::string_view key) {
    if (key == "accel_cutoff1_hz") return &c.accel_cutoff1_hz;
    if (key == "accel_cutoff2_hz") return &c.accel_cutoff2_hz;
    if (key == "accel_rate1_hz") return &c.accel_rate1_hz;
    if (key == "accel_rate2_hz") return &c.accel_rate2_hz;
    if (key == "axis_max_rate_hz") return &c.axis_max_rate_hz;
    if (key == "bounce_max_s") return &c.bounce_max_s;
    if (key == "bounce_ratio") return &c.bounce_ratio;
    if (key == "hold_fast_s") return &c.hold_fast_s;
    if (key == "hold_rate_hz") return &c.hold_rate_hz;
    if (key == "reverse_window_s") return &c.reverse_window_s;
    return nullptr;
}

bool parse_profile(std::string_view text, Profile& out, std::vector<std::string>& warnings) {
    json root = json::parse(text, nullptr, false, true); // no exceptions; allow comments
    if (root.is_discarded() || !root.is_object()) {
        warnings.emplace_back("profile is not a valid JSON object");
        return false;
    }
    if (root.contains("version") && root["version"] != 1)
        warnings.emplace_back("unknown profile version; reading it as version 1");
    if (!root.contains("controls")) return true;
    if (!root["controls"].is_array()) {
        warnings.emplace_back("\"controls\" must be an array");
        return true;
    }
    int index = 0;
    for (const auto& j : root["controls"]) {
        ++index;
        const std::string where = std::format("controls[{}]", index - 1);
        if (!j.is_object()) {
            warnings.push_back(where + ": not an object, skipped");
            continue;
        }
        ProfileEntry e;
        e.index = index - 1;
        bool ok = true;
        for (const auto& [key, v] : j.items()) {
            if (key.starts_with("_")) continue;
            std::string err;
            if (key == "match" || key == "label" || key == "object") {
                if (!v.is_string()) err = "must be a string";
                else (key == "match" ? e.match : key == "label" ? e.label : e.object) = v.get<std::string>();
            } else if (key == "detent_steps") {
                if (!v.is_boolean()) err = "must be true or false";
                else e.config.detent_steps = v.get<bool>();
            } else if (key == "ignore" || key == "invert") {
                if (!v.is_boolean()) err = "must be true or false";
                else (key == "ignore" ? e.config.ignore : e.config.invert) = v.get<bool>();
            } else if (auto* field = encoder_field(e.config, key)) {
                if (!v.is_number() || v.get<double>() < 0) err = "must be a number >= 0";
                else *field = v.get<double>();
            } else if (key == "step" || key == "step2") {
                if (!v.is_number() || v.get<double>() < 0) err = "must be a number >= 0";
                else (key == "step" ? e.config.step : e.config.step2) = v.get<double>();
            } else {
                std::size_t slot = 0;
                const std::string_view name = key == "push2" ? "pull" : std::string_view(key); // older name
                while (slot < kInputSlotNames.size() && kInputSlotNames[slot] != name) ++slot;
                if (slot == kInputSlotNames.size()) err = "unknown key";
                else parse_binding(v, e.config.inputs[slot], err);
            }
            if (!err.empty()) {
                warnings.push_back(std::format("{} \"{}\": {}", where, key, err));
                if (key == "match" || key == "label" || key == "object") ok = false;
            }
        }
        if (e.match.empty() && e.label.empty()) {
            warnings.push_back(where + ": needs \"match\" or \"label\", skipped");
            continue;
        }
        if (ok) out.entries.push_back(std::move(e));
    }
    return true;
}

} // namespace vrknob
