// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/profile.h"

#include "vrknob/paths.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <set>

namespace vrknob {

using nlohmann::json;
using ojson = nlohmann::ordered_json; // writing: keep key order

namespace {

std::string norm(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    std::string r(s);
    for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

} // namespace

bool identity_matches(const AircraftIdentity& profile, const AircraftIdentity& acf) {
    auto same = [](const std::string& p, const std::string& a) { return norm(p).empty() || norm(p) == norm(a); };
    return same(profile.studio, acf.studio) && same(profile.author, acf.author);
}

std::optional<AircraftIdentity> profile_aircraft(std::string_view text) {
    const json root = json::parse(text, nullptr, false, true);
    if (root.is_discarded() || !root.is_object() || !root.contains("aircraft") || !root["aircraft"].is_object())
        return std::nullopt;
    const json& a = root["aircraft"];
    auto str = [&](const char* k) { return a.contains(k) && a[k].is_string() ? a[k].get<std::string>() : std::string(); };
    return AircraftIdentity{str("studio"), str("author"), str("name")};
}

std::string set_profile_aircraft(std::string_view text, const AircraftIdentity& id) {
    ojson root = ojson::parse(text, nullptr, false, true);
    if (root.is_discarded() || !root.is_object()) root = ojson::object();
    ojson block = ojson::object();
    block["studio"] = id.studio;
    block["author"] = id.author;
    block["name"] = id.name;
    if (root.contains("aircraft")) {
        root["aircraft"] = block;
        return root.dump(2) + "\n";
    }
    // New key: after "version" (or the leading "_" notes), so it is near the top of the file.
    ojson out = ojson::object();
    bool placed = false;
    for (const auto& [k, v] : root.items()) {
        if (!placed && !k.starts_with("_") && k != "version") {
            out["aircraft"] = block;
            placed = true;
        }
        out[k] = v;
    }
    if (!placed) out["aircraft"] = block;
    return out.dump(2) + "\n";
}

namespace {

/// "<stem>.json" first, then "<stem> (...).json" sorted; only regular files.
std::vector<std::filesystem::path> profile_candidates(const std::filesystem::path& dir, std::string_view stem) {
    namespace fs = std::filesystem;
    std::vector<fs::path> out;
    std::error_code ec;
    const std::string plain = std::string(stem) + ".json", prefix = std::string(stem) + " (";
    if (fs::is_regular_file(dir / plain, ec)) out.push_back(dir / plain);
    std::set<fs::path> more;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string f = it->path().filename().string();
        if (f.size() > prefix.size() + 6 && f.starts_with(prefix) && f.ends_with(").json") &&
            it->is_regular_file(ec))
            more.insert(it->path());
    }
    out.insert(out.end(), more.begin(), more.end());
    return out;
}

/// File-name-safe text: letters, digits, space, '-', '_', '.'; others dropped; at most 40 chars.
std::string file_label(std::string_view s) {
    std::string r;
    for (char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == ' ' || c == '-' || c == '_' || c == '.') r += c;
        if (r.size() >= 40) break;
    }
    while (!r.empty() && (r.back() == ' ' || r.back() == '.')) r.pop_back();
    while (!r.empty() && r.front() == ' ') r.erase(0, 1);
    return r;
}

} // namespace

ProfileChoice choose_profile(const std::filesystem::path& plugin_dir, std::string_view acf_stem,
                             const AircraftIdentity& id) {
    namespace fs = std::filesystem;
    ProfileChoice c;
    const fs::path own_dir = plugin_dir / "profiles", community_dir = own_dir / "community";
    // Best candidate of a folder: matching "aircraft" > no "aircraft" (older profile).
    auto best = [&](const fs::path& dir, bool community) -> std::optional<fs::path> {
        std::optional<fs::path> matching, legacy;
        for (const auto& f : profile_candidates(dir, acf_stem)) {
            const auto text = read_text_file(f);
            const auto a = text ? profile_aircraft(*text) : std::nullopt;
            if (!a) {
                if (!legacy) legacy = f;
            } else if (identity_matches(*a, id)) {
                if (!matching) matching = f;
            } else {
                c.skipped.push_back(std::format("{}{} is for \"{}\" by {} / {}, not this aircraft ({} / {}): skipped",
                                                community ? "community/" : "", f.filename().string(), a->name,
                                                a->studio, a->author, id.studio, id.author));
            }
        }
        return matching ? matching : legacy;
    };
    const auto own = best(own_dir, false);
    const auto community = best(community_dir, true);
    if (own) {
        c.load = c.own = *own;
        return c;
    }
    if (community) {
        c.load = c.seed = *community;
        c.community = true;
    }
    // A new own file: "<stem>.json" unless that belongs to another aircraft.
    std::error_code ec;
    const fs::path plain = own_dir / (std::string(acf_stem) + ".json");
    if (!fs::exists(plain, ec)) {
        c.own = plain;
        return c;
    }
    std::string tag = file_label(id.studio);
    if (tag.empty()) tag = file_label(id.author);
    if (tag.empty()) tag = file_label(id.name);
    if (tag.empty()) tag = "2";
    for (int n = 1;; ++n) {
        const fs::path f = own_dir / std::format("{} ({}{}).json", acf_stem, tag, n == 1 ? "" : std::format(" {}", n));
        if (!fs::exists(f, ec)) {
            c.own = f;
            return c;
        }
    }
}

std::string profile_display_name(const ProfileChoice& c) {
    if (!c.load) return c.own.filename().string();
    return (c.community ? "community/" : "") + c.load->filename().string();
}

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

ojson binding_json(const InputBinding& b) {
    switch (b.kind) {
    case InputBinding::Kind::Default: return "default";
    case InputBinding::Kind::None: return "none";
    case InputBinding::Kind::Command: return ojson{{"command", b.command}};
    case InputBinding::Kind::Flip: return ojson{{"flip", b.dataref.to_string()}};
    case InputBinding::Kind::Set: return ojson{{"dataref", b.dataref.to_string()}, {"set", b.value}};
    case InputBinding::Kind::Toggle:
        return ojson{{"dataref", b.dataref.to_string()}, {"toggle", ojson::array({b.v1, b.v2})}};
    case InputBinding::Kind::Add: {
        ojson j{{"dataref", b.dataref.to_string()}, {"add", b.value}};
        if (b.min) j["min"] = *b.min;
        if (b.max) j["max"] = *b.max;
        if (b.wrap) j["wrap"] = true;
        return j;
    }
    }
    return "default";
}

/// Keys of an entry, in a stable order (bindings in slot order).
/// 0.1 mm precision for positions (keeps the profile readable).
double round_m(double v) { return std::round(v * 10000.0) / 10000.0; }

ojson entry_json(const ProfileEntry& e) {
    ojson j = ojson::object();
    if (!e.label.empty()) j["label"] = e.label;
    if (e.add) { // identified by "add" + label; "match" is implied
        ojson a = ojson::object();
        a["at"] = ojson::array({round_m(e.add->at[0]), round_m(e.add->at[1]), round_m(e.add->at[2])});
        if (e.add->radius > 0) a["radius"] = round_m(e.add->radius);
        j["add"] = a;
    } else if (!e.match.empty()) {
        j["match"] = e.match;
    }
    if (!e.object.empty()) j["object"] = e.object;
    const ControlConfig& c = e.config;
    if (c.ignore) j["ignore"] = true;
    if (c.gaze) j["gaze"] = *c.gaze;
    if (c.hands) j["hands"] = *c.hands;
    if (c.gaze_size > 1) j["gaze_size"] = c.gaze_size;
    if (c.hand_size > 1) j["hand_size"] = c.hand_size;
    if (c.invert) j["invert"] = true;
    if (c.swap) j["swap"] = true;
    if (c.step > 0) j["step"] = c.step;
    if (c.step2 > 0) j["step2"] = c.step2;
    if (c.detent_steps) j["detent_steps"] = *c.detent_steps;
    if (c.group) j["group"] = *c.group;
    const std::pair<const char*, const std::optional<double>*> opts[] = {
        {"axis_max_rate_hz", &c.axis_max_rate_hz}, {"bounce_max_s", &c.bounce_max_s},
        {"bounce_ratio", &c.bounce_ratio},         {"reverse_window_s", &c.reverse_window_s},
        {"accel_cutoff1_hz", &c.accel_cutoff1_hz}, {"accel_cutoff2_hz", &c.accel_cutoff2_hz},
        {"accel_rate1_hz", &c.accel_rate1_hz},     {"accel_rate2_hz", &c.accel_rate2_hz},
        {"hold_fast_s", &c.hold_fast_s},           {"hold_rate_hz", &c.hold_rate_hz}};
    for (const auto& [k, v] : opts)
        if (*v) j[k] = **v;
    for (std::size_t i = 0; i < c.inputs.size(); ++i)
        if (c.inputs[i].kind != InputBinding::Kind::Default) j[std::string(kInputSlotNames[i])] = binding_json(c.inputs[i]);
    return j;
}

bool same_key(const ojson& j, const std::string& label, const std::string& match, const std::string& object) {
    if (!j.is_object()) return false;
    auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
    const std::string m = j.contains("add") ? std::string(kAddedMatch) : str("match");
    return str("label") == label && m == match && str("object") == object;
}

} // namespace

bool responds(const ControlConfig& c, bool only_selected, TargetedBy by) {
    if (c.ignore) return false;
    return by == TargetedBy::Gaze ? c.gaze.value_or(!only_selected) : c.hands.value_or(true);
}

void set_responds(ControlConfig& c, bool only_selected, TargetedBy by, bool on) {
    if (responds(c, only_selected, by) == on) return;
    if (c.ignore) {
        c.ignore = false;
        c.gaze = c.hands = false;
    }
    auto& field = by == TargetedBy::Gaze ? c.gaze : c.hands;
    field.reset();
    if (responds(c, only_selected, by) != on) field = on;
    if (c.gaze == false && c.hands == false) {
        c.gaze.reset();
        c.hands.reset();
        c.ignore = true;
    }
}

bool parse_binding_text(std::string_view text, InputBinding& out, std::string& error) {
    const json j = json::parse(text, nullptr, false, true);
    if (j.is_discarded()) {
        error = "not valid JSON";
        return false;
    }
    InputBinding b;
    if (!parse_binding(j, b, error)) return false;
    out = b;
    return true;
}

std::string binding_text(const InputBinding& b) {
    const ojson j = binding_json(b);
    return j.dump();
}

bool same_binding(const InputBinding& a, const InputBinding& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
    case InputBinding::Kind::Default:
    case InputBinding::Kind::None: return true;
    case InputBinding::Kind::Command: return a.command == b.command;
    case InputBinding::Kind::Flip: return a.dataref == b.dataref;
    case InputBinding::Kind::Set: return a.dataref == b.dataref && a.value == b.value;
    case InputBinding::Kind::Toggle: return a.dataref == b.dataref && a.v1 == b.v1 && a.v2 == b.v2;
    case InputBinding::Kind::Add:
        return a.dataref == b.dataref && a.value == b.value && a.min == b.min && a.max == b.max && a.wrap == b.wrap;
    }
    return false;
}

bool config_is_default(const ControlConfig& c) {
    // Same fields as entry_json(), without building JSON (the control list checks every control
    // each frame).
    if (c.gaze || c.hands || c.gaze_size > 1 || c.hand_size > 1) return false;
    if (c.ignore || c.invert || c.swap || c.step > 0 || c.step2 > 0 || c.detent_steps || c.group) return false;
    for (const auto* o : {&c.axis_max_rate_hz, &c.bounce_max_s, &c.bounce_ratio, &c.reverse_window_s,
                          &c.accel_cutoff1_hz, &c.accel_cutoff2_hz, &c.accel_rate1_hz, &c.accel_rate2_hz,
                          &c.hold_fast_s, &c.hold_rate_hz})
        if (*o) return false;
    return std::all_of(c.inputs.begin(), c.inputs.end(),
                       [](const InputBinding& b) { return b.kind == InputBinding::Kind::Default; });
}

std::string profile_entry_text(const ProfileEntry& e) { return entry_json(e).dump(); }

std::string upsert_profile_entries(std::string_view text, const std::vector<ProfileEntry>& entries,
                                  const std::string& about) {
    ojson root = ojson::parse(text, nullptr, false, true); // parsed once, also for hundreds of entries
    if (root.is_discarded() || !root.is_object()) {
        root = ojson::object();
        root["_about"] = about;
        root["version"] = 1;
    }
    if (!root.contains("controls") || !root["controls"].is_array()) root["controls"] = ojson::array();
    ojson& list = root["controls"];
    for (const ProfileEntry& e : entries) {
        const ojson fresh = entry_json(e);
        const bool keep = e.add || !config_is_default(e.config); // added controls stay until removed
        bool done = false;
        for (std::size_t i = 0; i < list.size(); ++i) {
            if (!same_key(list[i], e.label, e.match, e.object)) continue;
            if (!keep) {
                list.erase(i);
            } else {
                ojson merged = ojson::object();
                for (const auto& [k, v] : list[i].items())
                    if (k.starts_with("_")) merged[k] = v; // notes stay
                for (const auto& [k, v] : fresh.items()) merged[k] = v;
                list[i] = merged;
            }
            done = true;
            break;
        }
        if (!done && keep) list.push_back(fresh);
    }
    return root.dump(2) + "\n";
}

std::string upsert_profile_entry(std::string_view text, const ProfileEntry& e, const std::string& about) {
    return upsert_profile_entries(text, {e}, about);
}

std::string set_group_name(std::string_view text, const std::string& auto_title, const std::string& name,
                           const std::string& about) {
    ojson root = ojson::parse(text, nullptr, false, true);
    if (root.is_discarded() || !root.is_object()) {
        root = ojson::object();
        root["_about"] = about;
        root["version"] = 1;
    }
    if (!root.contains("group_names") || !root["group_names"].is_object()) root["group_names"] = ojson::object();
    if (name.empty() || name == auto_title) root["group_names"].erase(auto_title);
    else root["group_names"][auto_title] = name;
    if (root["group_names"].empty()) root.erase("group_names");
    return root.dump(2) + "\n";
}

std::string set_gaze_only_selected(std::string_view text, bool on, const std::string& about) {
    ojson root = ojson::parse(text, nullptr, false, true);
    if (root.is_discarded() || !root.is_object()) {
        root = ojson::object();
        root["_about"] = about;
        root["version"] = 1;
    }
    if (on) root["gaze_only_selected"] = true;
    else root.erase("gaze_only_selected");
    return root.dump(2) + "\n";
}

std::optional<std::string> remove_profile_entry(std::string_view text, const std::string& label,
                                                const std::string& match, const std::string& object) {
    ojson root = ojson::parse(text, nullptr, false, true);
    if (root.is_discarded() || !root.is_object()) return std::nullopt;
    if (root.contains("controls") && root["controls"].is_array()) {
        ojson& list = root["controls"];
        for (std::size_t i = list.size(); i-- > 0;)
            if (same_key(list[i], label, match, object)) list.erase(i);
    }
    return root.dump(2) + "\n";
}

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
    if (root.contains("aircraft")) {
        const json& a = root["aircraft"];
        if (!a.is_object()) warnings.emplace_back("\"aircraft\" must be an object (studio, author, name)");
        else {
            AircraftIdentity id;
            for (auto [key, field] : {std::pair{"studio", &id.studio}, {"author", &id.author}, {"name", &id.name}})
                if (a.contains(key)) {
                    if (a[key].is_string()) *field = a[key].get<std::string>();
                    else warnings.push_back(std::string("aircraft \"") + key + "\": must be a string");
                }
            out.aircraft = id;
        }
    }
    if (root.contains("gaze_only_selected")) {
        if (root["gaze_only_selected"].is_boolean()) out.gaze_only_selected = root["gaze_only_selected"].get<bool>();
        else warnings.emplace_back("\"gaze_only_selected\" must be true or false");
    }
    if (root.contains("group_names")) {
        if (!root["group_names"].is_object()) warnings.emplace_back("\"group_names\" must be an object");
        else
            for (const auto& [k, v] : root["group_names"].items()) {
                if (v.is_string()) out.group_names[k] = v.get<std::string>();
                else warnings.push_back("group_names \"" + k + "\": must be a string");
            }
    }
    if (root.contains("dataref_values")) {
        if (!root["dataref_values"].is_object()) warnings.emplace_back("\"dataref_values\" must be an object");
        else
            for (const auto& [k, v] : root["dataref_values"].items()) {
                if (k.starts_with("_")) continue; // notes
                const DataRef d = DataRef::parse(k);
                if (d.empty() || d.is_command) warnings.push_back("dataref_values \"" + k + "\": not a dataref");
                else if (v.is_number()) out.dataref_values[d.to_string()] = v.get<double>();
                else if (v.is_boolean()) out.dataref_values[d.to_string()] = v.get<bool>() ? 1.0 : 0.0;
                else warnings.push_back("dataref_values \"" + k + "\": must be a number");
            }
    }
    if (root.contains("static_datarefs")) {
        if (!root["static_datarefs"].is_array()) warnings.emplace_back("\"static_datarefs\" must be an array of names");
        else
            for (const auto& v : root["static_datarefs"]) {
                if (!v.is_string() || DataRef::parse(v.get<std::string>()).empty())
                    warnings.emplace_back("static_datarefs: entries must be dataref names");
                else out.static_datarefs.push_back(DataRef::parse(v.get<std::string>()).to_string());
            }
    }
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
            } else if (key == "add") {
                // {"at": [x, y, z], "radius": r}
                AddedControl a;
                const bool at_ok = v.is_object() && v.contains("at") && v["at"].is_array() && v["at"].size() == 3 &&
                                   std::all_of(v["at"].begin(), v["at"].end(), [](const json& n) { return n.is_number(); });
                if (!at_ok) err = "must be {\"at\": [x, y, z], \"radius\": r}";
                else {
                    for (std::size_t k = 0; k < 3; ++k) a.at[k] = v["at"][k].get<double>();
                    if (v.contains("radius")) {
                        if (v["radius"].is_number() && v["radius"].get<double>() >= 0) a.radius = v["radius"].get<double>();
                        else err = "radius must be a number >= 0";
                    }
                    e.add = a;
                }
                if (!err.empty()) ok = false;
            } else if (key == "group") {
                if (!v.is_string()) err = "must be a string";
                else e.config.group = v.get<std::string>();
            } else if (key == "gaze" || key == "hands") {
                if (!v.is_boolean()) err = "must be true or false";
                else (key == "gaze" ? e.config.gaze : e.config.hands) = v.get<bool>();
            } else if (key == "gaze_size" || key == "hand_size") {
                if (!v.is_number() || v.get<double>() < 1 || v.get<double>() > kMaxResponseSize)
                    err = std::format("must be a number from 1 to {:g}", kMaxResponseSize);
                else (key == "gaze_size" ? e.config.gaze_size : e.config.hand_size) = v.get<double>();
            } else if (key == "detent_steps") {
                if (!v.is_boolean()) err = "must be true or false";
                else e.config.detent_steps = v.get<bool>();
            } else if (key == "ignore" || key == "invert" || key == "swap") {
                if (!v.is_boolean()) err = "must be true or false";
                else (key == "ignore" ? e.config.ignore : key == "invert" ? e.config.invert : e.config.swap) = v.get<bool>();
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
        if (e.add) {
            if (e.label.empty()) {
                warnings.push_back(where + ": an added control (\"add\") needs a \"label\", skipped");
                continue;
            }
            e.match = kAddedMatch;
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
