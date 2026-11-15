#include "vrknob/settings_io.h"

#include <nlohmann/json.hpp>

#include <format>
#include <functional>
#include <map>

namespace vrknob {

using nlohmann::ordered_json;

namespace {

// One table drives both reading and writing so they can't drift apart.
struct Field {
    std::function<ordered_json(const Settings&)> get;
    std::function<std::string(const ordered_json&, Settings&)> set; ///< returns an error or ""
};

template <class T> Field plain(T Settings::* m) {
    return {[m](const Settings& s) { return ordered_json(s.*m); },
            [m](const ordered_json& j, Settings& s) -> std::string {
                if constexpr (std::is_same_v<T, bool>) {
                    if (!j.is_boolean()) return "must be true or false";
                } else {
                    if (!j.is_number()) return "must be a number";
                }
                s.*m = j.get<T>();
                return {};
            }};
}

Field color(Rgba Settings::* m) {
    return {[m](const Settings& s) {
                const Rgba& c = s.*m;
                return ordered_json::array({c.r, c.g, c.b, c.a});
            },
            [m](const ordered_json& j, Settings& s) -> std::string {
                if (!j.is_array() || j.size() != 4) return "must be [r, g, b, a] with values 0..1";
                for (const auto& v : j)
                    if (!v.is_number()) return "must be [r, g, b, a] with values 0..1";
                s.*m = {j[0].get<float>(), j[1].get<float>(), j[2].get<float>(), j[3].get<float>()};
                return {};
            }};
}

template <class E> Field choice(E Settings::* m, std::vector<std::pair<E, const char*>> names) {
    return {[m, names](const Settings& s) {
                for (const auto& [e, n] : names)
                    if (e == s.*m) return ordered_json(n);
                return ordered_json(nullptr);
            },
            [m, names](const ordered_json& j, Settings& s) -> std::string {
                std::string all;
                for (const auto& [e, n] : names) {
                    if (j.is_string() && j.get<std::string>() == n) {
                        s.*m = e;
                        return {};
                    }
                    all += std::string(all.empty() ? "" : ", ") + "\"" + n + "\"";
                }
                return "must be one of " + all;
            }};
}

const std::vector<std::pair<const char*, Field>>& fields() {
    static const std::vector<std::pair<const char*, Field>> f{
        {"enabled", plain(&Settings::enabled)},
        {"mode", choice(&Settings::mode, {{TargetingMode::Always, "always"},
                                          {TargetingMode::PushToLock, "push_to_lock"}})},
        {"lock_timeout_s", plain(&Settings::lock_timeout_s)},
        {"cone_deg", plain(&Settings::cone_deg)},
        {"hysteresis_deg", plain(&Settings::hysteresis_deg)},
        {"occlusion_tolerance_m", plain(&Settings::occlusion_tolerance_m)},
        {"scene_radius_m", plain(&Settings::scene_radius_m)},
        {"moving_parts_occlude", plain(&Settings::moving_parts_occlude)},
        {"max_control_radius_m", plain(&Settings::max_control_radius_m)},
        {"concentric_primary", choice(&Settings::concentric_primary,
                                      {{ConcentricPrimary::Outer, "outer"},
                                       {ConcentricPrimary::Inner, "inner"},
                                       {ConcentricPrimary::Gazed, "gazed"}})},
        {"debounce_s", plain(&Settings::debounce_s)},
        {"reverse_window_s", plain(&Settings::reverse_window_s)},
        {"accel_cutoff1_hz", plain(&Settings::accel_cutoff1_hz)},
        {"accel_cutoff2_hz", plain(&Settings::accel_cutoff2_hz)},
        {"accel_rate1_hz", plain(&Settings::accel_rate1_hz)},
        {"accel_rate2_hz", plain(&Settings::accel_rate2_hz)},
        {"repeat_delay_s", plain(&Settings::repeat_delay_s)},
        {"repeat_hz", plain(&Settings::repeat_hz)},
        {"encoder_trace", plain(&Settings::encoder_trace)},
        {"highlight", plain(&Settings::highlight)},
        {"focus_color", color(&Settings::focus_color)},
        {"locked_color", color(&Settings::locked_color)},
        {"cross", plain(&Settings::cross)},
        {"info_window", plain(&Settings::info_window)},
        {"cross_surface_offset_m", plain(&Settings::cross_surface_offset_m)},
        {"cross_default_distance_m", plain(&Settings::cross_default_distance_m)},
    };
    return f;
}

} // namespace

bool parse_settings(std::string_view text, Settings& s, std::vector<std::string>& warnings) {
    const ordered_json root = ordered_json::parse(text, nullptr, false, true);
    if (root.is_discarded() || !root.is_object()) {
        warnings.emplace_back("settings file is not a valid JSON object");
        return false;
    }
    for (const auto& [key, v] : root.items()) {
        if (key.starts_with("_")) continue;
        const auto& f = fields();
        const auto it = std::find_if(f.begin(), f.end(), [&](const auto& p) { return key == p.first; });
        if (it == f.end()) {
            warnings.push_back(std::format("settings: unknown key \"{}\"", key));
            continue;
        }
        if (auto err = it->second.set(v, s); !err.empty())
            warnings.push_back(std::format("settings \"{}\": {}", key, err));
    }
    return true;
}

std::string settings_json(const Settings& s) {
    ordered_json j;
    for (const auto& [key, f] : fields()) j[key] = f.get(s);
    return j.dump(2) + "\n";
}

} // namespace vrknob
