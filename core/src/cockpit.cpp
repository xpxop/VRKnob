#include "vrknob/cockpit.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <numeric>

namespace vrknob {

namespace {
constexpr double kFeetToMetres = 0.3048;

bool contains_ci(std::string_view hay, std::string_view needle) {
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(), [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    });
    return it != hay.end();
}

/// Attachment transform of an _obja entry into the aircraft OBJ frame.
/// [verify] offset units (feet assumed) and rotation order; all zero for the Laminar C172.
Mat4 attachment_transform(const AcfObject& a) {
    return Mat4::translation(a.offset_raw * kFeetToMetres) * Mat4::rotation({0, 1, 0}, -a.psi) *
           Mat4::rotation({1, 0, 0}, a.the) * Mat4::rotation({0, 0, 1}, -a.phi);
}

/// True if the chain moves geometry with a dataref (rotate/translate driven by a value).
bool chain_moves(const Obj8& obj, int chain) {
    for (int op : obj.chains[static_cast<std::size_t>(chain)]) {
        const AnimOp& a = obj.anims[static_cast<std::size_t>(op)];
        if ((a.kind == AnimKind::Rotate || a.kind == AnimKind::Translate) && !a.dataref.empty())
            return true;
    }
    return false;
}

Sphere enclose(const std::vector<ControlPart>& parts) {
    Vec3 c;
    for (const auto& p : parts) c += p.bounds.center;
    c = c / static_cast<double>(parts.size());
    double r = 0;
    for (const auto& p : parts) r = std::max(r, length(p.bounds.center - c) + p.bounds.radius);
    return {c, r};
}
} // namespace

PartKind part_kind(ManipType t) {
    switch (t) {
    case ManipType::CommandKnob:
    case ManipType::CommandKnob2:
    case ManipType::AxisKnob:
    case ManipType::DragRotate:
    case ManipType::Wrap: return PartKind::Rotary;
    case ManipType::Command:
    case ManipType::Push:
    case ManipType::Radio:
    case ManipType::Toggle: return PartKind::Push;
    case ManipType::CommandSwitchUpDown:
    case ManipType::CommandSwitchUpDown2:
    case ManipType::CommandSwitchLeftRight:
    case ManipType::CommandSwitchLeftRight2:
    case ManipType::AxisSwitchUpDown:
    case ManipType::AxisSwitchLeftRight: return PartKind::Switch;
    default: return PartKind::Other;
    }
}

std::vector<Control> group_parts(std::vector<ControlPart> parts) {
    const std::size_t n = parts.size();
    std::vector<std::size_t> parent(n);
    std::iota(parent.begin(), parent.end(), std::size_t{0});
    auto find = [&](std::size_t i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = i + 1; j < n; ++j) {
            const bool i_small = parts[i].bounds.radius <= parts[j].bounds.radius;
            const ControlPart& small = i_small ? parts[i] : parts[j];
            const ControlPart& large = i_small ? parts[j] : parts[i];
            const double d = length(small.bounds.center - large.bounds.center);
            const double rs = small.bounds.radius, rl = large.bounds.radius;
            // Same spot (e.g. a knob and its push function share one hotspot).
            const bool coincident = d < 0.5 * rs;
            // The smaller part's centre lies inside the larger knob: an inner knob (clearly
            // smaller, but not tiny) or a push button in the knob's centre. Inner knobs often
            // stick out of the outer knob's bounding sphere, so only the centre is tested.
            const bool inside = d < rl && large.kind == PartKind::Rotary;
            const bool inner_knob = small.kind == PartKind::Rotary && rs <= 0.8 * rl && rs >= 0.3 * rl;
            const bool push_in_knob = small.kind == PartKind::Push;
            if (coincident || (inside && (inner_knob || push_in_knob))) parent[find(i)] = find(j);
        }

    std::vector<Control> out;
    std::vector<std::ptrdiff_t> slot(n, -1);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t r = find(i);
        if (slot[r] < 0) {
            slot[r] = static_cast<std::ptrdiff_t>(out.size());
            out.emplace_back();
        }
        out[static_cast<std::size_t>(slot[r])].parts.push_back(std::move(parts[i]));
    }
    for (auto& c : out) c.bounds = enclose(c.parts);
    return out;
}

void assign_roles(Control& c, ConcentricPrimary concentric) {
    c.outer = c.inner = c.primary = c.secondary = c.push = -1;
    std::vector<int> rotary;
    for (std::size_t i = 0; i < c.parts.size(); ++i)
        if (c.parts[i].kind == PartKind::Rotary) rotary.push_back(static_cast<int>(i));
    std::stable_sort(rotary.begin(), rotary.end(), [&](int a, int b) {
        return c.parts[static_cast<std::size_t>(a)].bounds.radius >
               c.parts[static_cast<std::size_t>(b)].bounds.radius;
    });
    if (!rotary.empty()) c.outer = rotary[0];
    if (rotary.size() > 1) c.inner = rotary[1];

    auto first_of = [&](PartKind k) {
        for (std::size_t i = 0; i < c.parts.size(); ++i)
            if (c.parts[i].kind == k) return static_cast<int>(i);
        return -1;
    };
    c.push = first_of(PartKind::Push);

    if (c.outer >= 0) {
        // Gazed is resolved per input from the part hit; outer is its default.
        const bool inner_first = concentric == ConcentricPrimary::Inner && c.inner >= 0;
        c.primary = inner_first ? c.inner : c.outer;
        c.secondary = inner_first ? c.outer : c.inner;
    } else {
        for (PartKind k : {PartKind::Switch, PartKind::Other, PartKind::Push}) {
            c.primary = first_of(k);
            if (c.primary >= 0) break;
        }
    }
    const int lab = c.primary >= 0 ? c.primary : 0;
    c.label = c.parts.empty() ? std::string{} : c.parts[static_cast<std::size_t>(lab)].label;
}

std::vector<std::vector<Triangle>> control_triangles(const Cockpit& cp) {
    std::vector<std::vector<Triangle>> out(cp.controls.size());
    const auto& tris = cp.hotspots.triangles();
    const auto& ids = cp.hotspots.ids();
    for (std::size_t i = 0; i < tris.size(); ++i) {
        const std::size_t c = hotspot_control(ids[i]);
        if (c < out.size()) out[c].push_back(tris[i]);
    }
    return out;
}

std::vector<DataRef> referenced_datarefs(const AircraftModel& model) {
    std::vector<DataRef> out;
    auto add = [&](const DataRef& d) {
        if (d.empty() || d.is_command) return;
        if (std::find(out.begin(), out.end(), d) == out.end()) out.push_back(d);
    };
    for (const auto& o : model.objects) {
        add(o.attachment.hide_dataref);
        if (!o.ok()) continue;
        for (const auto& a : o.obj.anims) add(a.dataref);
    }
    return out;
}

bool entry_selects(const ProfileEntry& e, const Control& c) {
    for (const auto& p : c.parts) {
        if (!e.object.empty() && p.object_file.find(e.object) == std::string::npos) continue;
        const bool sig = e.match.empty() || p.signature == e.match;
        const bool lab = e.label.empty() || p.label == e.label || c.label == e.label;
        if (sig && lab) return true;
    }
    return false;
}

std::string profile_template(const Cockpit& cp, const std::string& aircraft) {
    // Hand-formatted (one control per block) so the file is easy to read and copy from.
    auto q = [](const std::string& s) {
        std::string o = "\"";
        for (char ch : s) {
            if (ch == '"' || ch == '\\') o += '\\';
            if (static_cast<unsigned char>(ch) < 0x20) continue;
            o += ch;
        }
        return o + "\"";
    };
    auto role = [](const Control& c, std::size_t i) {
        const int k = static_cast<int>(i);
        if (k == c.primary) return "turn";
        if (k == c.secondary) return "turn2";
        if (k == c.push) return "push";
        return "other";
    };
    std::string s = "{\n  \"_about\": " + q("VRKnob profile template for " + aircraft +
                                         ". Copy entries into profiles/<aircraft>.json and add fields "
                                         "(ignore, invert, step, step2, cw, ccw, cw2, ccw2, push, push2).") +
                    ",\n  \"version\": 1,\n  \"controls\": [\n";
    for (std::size_t i = 0; i < cp.controls.size(); ++i) {
        const Control& c = cp.controls[i];
        const auto& main = c.parts[static_cast<std::size_t>(c.primary >= 0 ? c.primary : 0)];
        s += "    {\n      \"label\": " + q(c.label) + ",\n      \"match\": " + q(main.signature) +
             ",\n      \"_object\": " + q(main.object_file) + ",\n      \"_parts\": [";
        for (std::size_t p = 0; p < c.parts.size(); ++p)
            s += (p ? ", " : "") + q(std::string(role(c, p)) + ": " + c.parts[p].signature);
        s += "]\n    }";
        s += i + 1 < cp.controls.size() ? ",\n" : "\n";
    }
    return s + "  ]\n}\n";
}

Cockpit build_cockpit(const AircraftModel& model, const ValueFn& values, const Settings& settings,
                      const Profile* profile) {
    Cockpit cp;
    cp.cg_offset =
        Vec3{0, model.acf.cg_y_ft.value_or(0), model.acf.cg_z_ft.value_or(0)} * kFeetToMetres;
    if (model.acf.pilot_eye_ft) cp.pilot_eye = *model.acf.pilot_eye_ft * kFeetToMetres;
    else cp.warnings.emplace_back("no pilot eye point in the .acf; scene culling uses the origin");

    std::vector<ControlPart> parts;
    std::vector<std::vector<Triangle>> part_tris;
    std::vector<Triangle> scene_tris;
    std::vector<std::uint32_t> scene_ids;
    const double r2 = settings.scene_radius_m * settings.scene_radius_m;

    for (std::size_t oi = 0; oi < model.objects.size(); ++oi) {
        const LoadedObject& lo = model.objects[oi];
        if (!lo.ok()) continue;
        if (!lo.attachment.hide_dataref.empty() && values(lo.attachment.hide_dataref) != 0.0)
            continue;
        const Obj8& obj = lo.obj;
        const Mat4 xf = attachment_transform(lo.attachment);

        // Hotspots: every interactive, visible manipulator.
        const auto geo = build_manip_geometry(obj, values, xf);
        for (const auto& g : geo) {
            const Manipulator& m = obj.manips[static_cast<std::size_t>(g.manip)];
            if (!m.interactive() || g.triangles.empty()) continue;
            if (g.bounds.radius > settings.max_control_radius_m) {
                cp.warnings.push_back(std::format("ignored large hotspot \"{}\" (r = {:.2f} m) in {}",
                                                  m.label(), g.bounds.radius, lo.attachment.file));
                continue;
            }
            parts.push_back({static_cast<int>(oi), g.manip, m.type, part_kind(m.type), g.bounds,
                             m.label(), manip_signature(m), lo.attachment.file});
            part_tris.push_back(g.triangles);
        }

        // Scene: visible, non-manipulator geometry near the pilot; moving parts only if
        // settings.moving_parts_occlude. Glass is skipped so
        // the gaze passes through windows.
        if (contains_ci(lo.attachment.file, "glass")) continue;
        std::vector<ChainPose> poses(obj.chains.size());
        std::vector<int> state(obj.chains.size(), 0); // 0 = unknown, 1 = usable, 2 = skip
        for (const auto& b : obj.batches) {
            if (b.manip >= 0 || b.lod != 0 || b.draw_disabled) continue;
            const auto ci = static_cast<std::size_t>(b.chain);
            if (state[ci] == 0) {
                poses[ci] = evaluate_chain(obj, b.chain, values);
                state[ci] = (poses[ci].visible &&
                             (settings.moving_parts_occlude || !chain_moves(obj, b.chain)))
                                ? 1
                                : 2;
            }
            if (state[ci] != 1) continue;
            const Mat4 m = xf * poses[ci].transform;
            for (std::uint32_t k = b.offset; k + 2 < b.offset + b.count; k += 3) {
                const Triangle t{m.transform_point(obj.vertices[obj.indices[k]]),
                                 m.transform_point(obj.vertices[obj.indices[k + 1]]),
                                 m.transform_point(obj.vertices[obj.indices[k + 2]])};
                auto near = [&](const Vec3& p) { return dot(p - cp.pilot_eye, p - cp.pilot_eye) <= r2; };
                if (near(t.a) || near(t.b) || near(t.c)) {
                    scene_tris.push_back(t);
                    scene_ids.push_back(static_cast<std::uint32_t>(oi));
                }
            }
        }
    }

    // Group parts into controls; keep each part's triangles with it through the grouping.
    std::vector<std::pair<int, int>> keys;
    keys.reserve(parts.size());
    for (const auto& p : parts) keys.emplace_back(p.object, p.manip);
    cp.controls = group_parts(parts);
    for (auto& c : cp.controls) assign_roles(c, settings.concentric_primary);

    if (profile) {
        cp.profile_entries = static_cast<int>(profile->entries.size());
        for (const auto& e : profile->entries) {
            int n = 0;
            for (auto& c : cp.controls)
                if (entry_selects(e, c)) {
                    c.config = e.config;
                    c.config.from_profile = true;
                    ++n;
                }
            if (n == 0)
                cp.warnings.push_back(std::format("profile controls[{}] selects no control (match \"{}\", label \"{}\")",
                                                  e.index, e.match, e.label));
        }
        for (const auto& c : cp.controls) {
            cp.profile_matched += c.config.from_profile ? 1 : 0;
            cp.profile_ignored += c.config.ignore ? 1 : 0;
        }
    }

    std::vector<Triangle> hot_tris;
    std::vector<std::uint32_t> hot_ids;
    for (std::size_t ci = 0; ci < cp.controls.size(); ++ci) {
        const auto& c = cp.controls[ci];
        if (c.parts.size() > 255) cp.warnings.emplace_back("control with more than 255 parts: " + c.label);
        if (c.config.ignore) continue; // not a gaze target
        for (std::size_t pi = 0; pi < c.parts.size() && pi < 256; ++pi) {
            const auto key = std::make_pair(c.parts[pi].object, c.parts[pi].manip);
            const auto k = static_cast<std::size_t>(std::find(keys.begin(), keys.end(), key) - keys.begin());
            for (const auto& t : part_tris[k]) {
                hot_tris.push_back(t);
                hot_ids.push_back(encode_hotspot(ci, pi));
            }
        }
    }
    cp.hotspots = TriangleBvh(std::move(hot_tris), std::move(hot_ids));
    cp.scene = TriangleBvh(std::move(scene_tris), std::move(scene_ids));
    return cp;
}

} // namespace vrknob
