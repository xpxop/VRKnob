// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/groups.h"

#include "vrknob/cockpit.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numeric>
#include <set>

namespace vrknob {

namespace {

constexpr double kLink = 0.06;      ///< controls closer than this (and same object behind) = one panel
constexpr double kAttach = 0.12;    ///< groups of 1-2 controls join a group this close
constexpr std::size_t kMinGroup = 3;

const std::vector<std::string>& area_order() {
    static const std::vector<std::string> a{"Overhead", "Glareshield", "Main panel", "Pedestal", "Side", "Other"};
    return a;
}
const std::vector<std::string>& side_order() {
    static const std::vector<std::string> s{"Captain", "Centre", "F/O"};
    return s;
}

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/// What lies behind one control: object index (-1 none) and the surface normal turned to the eye.
struct Behind {
    int object = -1;
    Vec3 normal;
    bool has_normal = false;
};

Behind behind(const Cockpit& cp, const Control& c) {
    Behind b;
    const Vec3 to = c.bounds.center - cp.pilot_eye;
    if (length(to) < 1e-6) return b;
    const Vec3 dir = normalize(to);
    const Ray ray{c.bounds.center - dir * (c.bounds.radius * 0.5), dir};
    const auto h = cp.scene.raycast(ray, 0.3);
    if (!h) return b;
    b.object = static_cast<int>(h->id);
    const Triangle& t = cp.scene.triangles()[h->tri];
    Vec3 n = cross(t.b - t.a, t.c - t.a);
    if (length(n) < 1e-12) return b;
    n = normalize(n);
    if (dot(n, dir) > 0) n = n * -1.0; // towards the eye
    b.normal = n;
    b.has_normal = true;
    return b;
}

std::string area_of(const Vec3& n, bool has_normal, double elevation_deg) {
    if (!has_normal) { // direction only
        if (elevation_deg > 20) return "Overhead";
        if (elevation_deg < -45) return "Pedestal";
        return elevation_deg > -14 ? "Glareshield" : "Main panel";
    }
    if (n.y < -0.35) return "Overhead";
    if (std::abs(n.x) > 0.6) return "Side";
    if (n.y > 0.55) return "Pedestal";
    return elevation_deg > -14 ? "Glareshield" : "Main panel";
}

std::string side_of(double x, double eye_x) {
    const double centre = std::max(0.08, 0.25 * std::abs(eye_x));
    return x < -centre ? "Captain" : x > centre ? "F/O" : "Centre";
}

bool stop_word(const std::string& w) {
    static const std::set<std::string> s{"the",  "a",       "of",     "to",     "and",    "on",   "off",  "from",
                                         "here", "will",    "this",   "button", "switch", "knob", "cover", "sim",
                                         "push", "toggle",  "command", "for",   "in",     "with", "is",   "be",
                                         "set",  "located", "select",  "mode",  "light",  "lights"};
    return s.contains(lower(w));
}

/// Name of a group from its controls' labels / commands / the object behind it.
std::string group_name(const Cockpit& cp, const AircraftModel& model, const std::vector<int>& members, int object) {
    std::map<std::string, int> words, tokens, folders;
    std::map<std::string, std::string> spelling;
    for (int i : members) {
        const Control& c = cp.controls[static_cast<std::size_t>(i)];
        std::set<std::string> seen;
        std::string w;
        auto flush = [&] {
            if (w.size() >= 2 && std::isalpha(static_cast<unsigned char>(w[0])) && !stop_word(w) &&
                w.find('/') == std::string::npos && seen.insert(lower(w)).second) {
                ++words[lower(w)];
                if (!spelling.contains(lower(w))) spelling[lower(w)] = w;
            }
            w.clear();
        };
        for (char ch : c.label) {
            if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '/') w += ch;
            else flush();
        }
        flush();
        // Command token: last path element up to the first '_' (laminar/B738/button/fmc1_3R -> fmc1).
        const auto& sig = c.parts[static_cast<std::size_t>(c.primary >= 0 ? c.primary : 0)].signature;
        const auto sp = sig.find(' ');
        if (sp != std::string::npos) {
            std::string first = sig.substr(sp + 1, sig.find(' ', sp + 1) - sp - 1);
            // Folder of the command (laminar/B738/autopilot/alt_hld_press -> autopilot), unless generic.
            static const std::set<std::string> generic{"button", "push_button", "toggle_switch", "knob", "switch",
                                                       "switches", "command", "commands", "sim", "laminar", "cockpit",
                                                       "cockpit2", "actuators", "controls"};
            if (const auto slash = first.rfind('/'); slash != std::string::npos && slash > 0) {
                const auto prev = first.rfind('/', slash - 1);
                const std::string folder = first.substr(prev == std::string::npos ? 0 : prev + 1,
                                                        slash - (prev == std::string::npos ? 0 : prev + 1));
                if (!generic.contains(lower(folder))) ++folders[folder];
            }
            first = first.substr(first.rfind('/') + 1);
            first = first.substr(0, first.find('_'));
            if (!first.empty()) ++tokens[first];
        }
    }
    const int n = static_cast<int>(members.size());
    std::vector<std::pair<std::string, int>> ranked(words.begin(), words.end());
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::string name;
    int used = 0;
    for (const auto& [w, k] : ranked) {
        if (k < std::max(2, n / 3) || used == 2) break;
        std::string s = spelling[w];
        if (std::all_of(s.begin(), s.end(), [](char ch) { return !std::islower(static_cast<unsigned char>(ch)); }))
            ; // keep acronyms (EFIS, CAPT)
        else
            s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
        name += (name.empty() ? "" : " ") + s;
        ++used;
    }
    if (!name.empty()) return name;
    const auto best = std::max_element(tokens.begin(), tokens.end(),
                                       [](const auto& a, const auto& b) { return a.second < b.second; });
    if (best != tokens.end() && best->second * 2 >= n) {
        std::string t = best->first;
        for (auto& ch : t) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return t;
    }
    const auto folder = std::max_element(folders.begin(), folders.end(),
                                         [](const auto& a, const auto& b) { return a.second < b.second; });
    if (folder != folders.end() && folder->second * 2 >= n) {
        std::string f = folder->first;
        std::replace(f.begin(), f.end(), '_', ' ');
        f[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(f[0])));
        return f;
    }
    if (object >= 0) {
        std::string f = model.objects[static_cast<std::size_t>(object)].attachment.file;
        f = f.substr(f.find_last_of("/\\") + 1);
        if (const auto dot_pos = f.rfind('.'); dot_pos != std::string::npos) f.resize(dot_pos);
        return f;
    }
    return "Controls";
}

void sort_groups(std::vector<ControlGroup>& groups) {
    auto rank = [](const std::vector<std::string>& order, const std::string& v) {
        const auto it = std::find(order.begin(), order.end(), v);
        return static_cast<int>(it - order.begin());
    };
    std::stable_sort(groups.begin(), groups.end(), [&](const ControlGroup& a, const ControlGroup& b) {
        const int aa = rank(area_order(), a.area), ba = rank(area_order(), b.area);
        if (aa != ba) return aa < ba;
        const int as = rank(side_order(), a.side), bs = rank(side_order(), b.side);
        if (as != bs) return as < bs;
        const bool ao = a.name == "Other", bo = b.name == "Other"; // "Other" last within area/side
        if (ao != bo) return bo;
        return lower(a.name) < lower(b.name);
    });
}

} // namespace

void compute_groups(Cockpit& cp, const AircraftModel& model) {
    const std::size_t n = cp.controls.size();
    cp.auto_groups.clear();
    cp.auto_group.assign(n, -1);
    if (n == 0) return;
    std::vector<Behind> info(n);
    for (std::size_t i = 0; i < n; ++i) info[i] = behind(cp, cp.controls[i]);

    // Single-linkage clusters: close together and the same object behind them.
    std::vector<int> parent(n);
    std::iota(parent.begin(), parent.end(), 0);
    auto find = [&](int a) {
        while (parent[static_cast<std::size_t>(a)] != a)
            a = parent[static_cast<std::size_t>(a)] = parent[static_cast<std::size_t>(parent[static_cast<std::size_t>(a)])];
        return a;
    };
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = i + 1; j < n; ++j)
            if (info[i].object == info[j].object &&
                length(cp.controls[i].bounds.center - cp.controls[j].bounds.center) < kLink)
                parent[static_cast<std::size_t>(find(static_cast<int>(i)))] = find(static_cast<int>(j));
    std::map<int, std::vector<int>> clusters;
    for (std::size_t i = 0; i < n; ++i) clusters[find(static_cast<int>(i))].push_back(static_cast<int>(i));

    // Small clusters join the nearest big one within kAttach.
    std::vector<std::vector<int>> big, small;
    for (auto& [root, m] : clusters) (m.size() >= kMinGroup ? big : small).push_back(std::move(m));
    std::vector<std::vector<int>> leftovers;
    for (auto& s : small) {
        double best = kAttach;
        int target = -1;
        for (std::size_t g = 0; g < big.size(); ++g)
            for (int a : s)
                for (int b : big[g]) {
                    const double d = length(cp.controls[static_cast<std::size_t>(a)].bounds.center -
                                            cp.controls[static_cast<std::size_t>(b)].bounds.center);
                    if (d < best) best = d, target = static_cast<int>(g);
                }
        if (target >= 0) big[static_cast<std::size_t>(target)].insert(big[static_cast<std::size_t>(target)].end(), s.begin(), s.end());
        else leftovers.push_back(std::move(s));
    }

    // Area, side and name per cluster.
    auto describe = [&](const std::vector<int>& m, ControlGroup& g) {
        Vec3 centre, normal;
        int normals = 0;
        std::map<int, int> objects;
        for (int i : m) {
            const auto& b = info[static_cast<std::size_t>(i)];
            centre = centre + cp.controls[static_cast<std::size_t>(i)].bounds.center;
            if (b.has_normal) normal = normal + b.normal, ++normals;
            ++objects[b.object];
        }
        centre = centre / static_cast<double>(m.size());
        const Vec3 to = centre - cp.pilot_eye;
        const double el = length(to) > 1e-6 ? rad_to_deg(std::asin(std::clamp(to.y / length(to), -1.0, 1.0))) : 0;
        g.area = area_of(normals ? normalize(normal) : Vec3{}, normals > 0, el);
        g.side = side_of(centre.x, cp.pilot_eye.x);
        const int object = std::max_element(objects.begin(), objects.end(), [](const auto& a, const auto& b) {
                               return a.second < b.second;
                           })->first;
        return object;
    };
    for (const auto& m : big) {
        ControlGroup g;
        const int object = describe(m, g);
        g.name = group_name(cp, model, m, object);
        g.controls = m;
        cp.auto_groups.push_back(std::move(g));
    }
    std::map<std::pair<std::string, std::string>, std::size_t> other; // (area, side) -> group
    for (const auto& m : leftovers) {
        ControlGroup g;
        describe(m, g);
        const auto key = std::make_pair(g.area, g.side);
        if (!other.contains(key)) {
            g.name = "Other";
            other[key] = cp.auto_groups.size();
            cp.auto_groups.push_back(g);
        }
        auto& dst = cp.auto_groups[other[key]].controls;
        dst.insert(dst.end(), m.begin(), m.end());
    }
    sort_groups(cp.auto_groups);
    // Unique titles ("... 2").
    std::map<std::string, int> seen;
    for (auto& g : cp.auto_groups) {
        const int k = ++seen[g.title()];
        if (k > 1) g.name += " " + std::to_string(k);
        g.auto_title = g.title();
    }
    for (std::size_t gi = 0; gi < cp.auto_groups.size(); ++gi)
        for (int c : cp.auto_groups[gi].controls) cp.auto_group[static_cast<std::size_t>(c)] = static_cast<int>(gi);
}

void apply_groups(Cockpit& cp, const std::map<std::string, std::string>& renames) {
    cp.group_names = renames;
    std::vector<ControlGroup> groups = cp.auto_groups;
    for (auto& g : groups) {
        g.controls.clear();
        if (const auto it = renames.find(g.auto_title); it != renames.end() && !it->second.empty()) g.name = it->second;
    }
    auto find_group = [&](const std::string& want) -> int {
        for (std::size_t i = 0; i < groups.size(); ++i)
            if (groups[i].title() == want || groups[i].name == want || groups[i].auto_title == want)
                return static_cast<int>(i);
        return -1;
    };
    for (std::size_t c = 0; c < cp.controls.size(); ++c) {
        const int auto_g = c < cp.auto_group.size() ? cp.auto_group[c] : -1;
        int g = auto_g;
        if (const auto& want = cp.controls[c].config.group; want && !want->empty()) {
            g = find_group(*want);
            if (g < 0) { // a new group in the control's own area / side
                ControlGroup ng;
                ng.area = auto_g >= 0 ? groups[static_cast<std::size_t>(auto_g)].area : "Other";
                ng.side = auto_g >= 0 ? groups[static_cast<std::size_t>(auto_g)].side : "Centre";
                ng.name = *want;
                if (const auto bar = want->rfind(" | "); bar != std::string::npos) ng.name = want->substr(bar + 3);
                groups.push_back(std::move(ng));
                g = static_cast<int>(groups.size()) - 1;
            }
        }
        if (g < 0) { // not grouped (no automatic group): "Other | Centre | Other"
            g = find_group("Other | Centre | Other");
            if (g < 0) {
                groups.push_back({"Other", "Centre", "Other", "Other | Centre | Other", {}});
                g = static_cast<int>(groups.size()) - 1;
            }
        }
        groups[static_cast<std::size_t>(g)].controls.push_back(static_cast<int>(c));
    }
    std::erase_if(groups, [](const ControlGroup& g) { return g.controls.empty(); });
    sort_groups(groups);
    cp.control_group.assign(cp.controls.size(), -1);
    for (std::size_t gi = 0; gi < groups.size(); ++gi) {
        auto& m = groups[gi].controls;
        std::stable_sort(m.begin(), m.end(), [&](int a, int b) {
            return lower(cp.controls[static_cast<std::size_t>(a)].label) < lower(cp.controls[static_cast<std::size_t>(b)].label);
        });
        for (int c : m) cp.control_group[static_cast<std::size_t>(c)] = static_cast<int>(gi);
    }
    cp.groups = std::move(groups);
}

} // namespace vrknob
