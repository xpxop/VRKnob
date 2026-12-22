// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/cockpit.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <cmath>
#include <map>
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

/// Icosphere (80 triangles) around `c`.
std::vector<Triangle> sphere_triangles(const Vec3& c, double r) {
    const double t = (1.0 + std::sqrt(5.0)) / 2.0;
    std::vector<Vec3> v{{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                        {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    const int f[20][3] = {{0, 11, 5}, {0, 5, 1},  {0, 1, 7},   {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
                          {11, 10, 2}, {10, 7, 6}, {7, 1, 8},  {3, 9, 4},  {3, 4, 2},   {3, 2, 6}, {3, 6, 8},
                          {3, 8, 9},  {4, 9, 5},  {2, 4, 11}, {6, 2, 10}, {8, 6, 7},   {9, 8, 1}};
    auto on = [&](Vec3 p) { return c + normalize(p) * r; };
    std::vector<Triangle> out;
    for (const auto& tri : f) {
        const Vec3 a = v[static_cast<std::size_t>(tri[0])], b = v[static_cast<std::size_t>(tri[1])],
                   d = v[static_cast<std::size_t>(tri[2])];
        const Vec3 ab = (a + b) * 0.5, bd = (b + d) * 0.5, da = (d + a) * 0.5;
        for (const auto& [p, q, w] : {std::array{a, ab, da}, std::array{b, bd, ab}, std::array{d, da, bd},
                                      std::array{ab, bd, da}})
            out.push_back({on(p), on(q), on(w)});
    }
    return out;
}

/// True if the chain moves geometry with a dataref (rotate/translate driven by a value).
/// Datarefs in `fixed` (profile "static_datarefs") don't count: their geometry is posed at the
/// current value and treated as static.
bool chain_moves(const Obj8& obj, int chain, const std::vector<std::string>& fixed = {}) {
    for (int op : obj.chains[static_cast<std::size_t>(chain)]) {
        const AnimOp& a = obj.anims[static_cast<std::size_t>(op)];
        if ((a.kind == AnimKind::Rotate || a.kind == AnimKind::Translate) && !a.dataref.empty() &&
            std::find(fixed.begin(), fixed.end(), a.dataref.to_string()) == fixed.end())
            return true;
    }
    return false;
}

Sphere bounds_of(const std::vector<Triangle>& tris) {
    if (tris.empty()) return {};
    Vec3 sum;
    for (const auto& t : tris) sum += t.a + t.b + t.c;
    const Vec3 c = sum / (3.0 * static_cast<double>(tris.size()));
    double r2 = 0;
    for (const auto& t : tris)
        for (const Vec3& p : {t.a, t.b, t.c}) r2 = std::max(r2, dot(p - c, p - c));
    return {c, std::sqrt(r2)};
}

// _obj_flags bits as observed in the Laminar C172 and the Zibo 737 (not documented):
//   1: drawn in the inside / cockpit view (all cockpit objects; not wings, gear, fuselage shell)
//   2: glass lighting = translucent (windows, dust/fuzz, display tint, HUD glass)
constexpr long long kObjFlagInside = 1;
constexpr long long kObjFlagGlass = 2;

bool in_scene(const AcfObject& a, bool uses_inside_flag) {
    if ((a.flags & kObjFlagGlass) != 0 || contains_ci(a.file, "glass")) return false;
    return !uses_inside_flag || (a.flags & kObjFlagInside) != 0;
}

bool object_hidden(const AcfObject& a, const ValueFn& values) {
    return !a.hide_dataref.empty() && values(a.hide_dataref) != 0.0;
}

/// Poses a part: `posed` = visible batches, `visible`, `bounds` (from all batches, so hidden
/// parts still have a position for grouping and the template).
void pose_part(ControlPart& p, const Obj8& obj, const ValueFn& values, bool hidden_object) {
    p.posed.clear();
    std::vector<Triangle> all;
    bool any_visible = false;
    for (const auto& b : p.batches) {
        const ChainPose pose = evaluate_chain(obj, b.chain, values);
        const Mat4 m = p.object_xf * pose.transform;
        const bool vis = pose.visible && !hidden_object;
        for (const auto& t : b.raw) {
            const Triangle w{m.transform_point(t.a), m.transform_point(t.b), m.transform_point(t.c)};
            all.push_back(w);
            if (vis) p.posed.push_back(w);
        }
        any_visible = any_visible || vis;
    }
    p.visible = any_visible;
    p.bounds = bounds_of(all);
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

PartKind part_kind(ManipType t, std::string_view cursor) {
    const PartKind k = part_kind(t);
    if (k != PartKind::Push && cursor.starts_with("rotate")) return PartKind::Rotary;
    return k;
}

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
            // Two knobs whose centres are closer than 1.25 x the larger radius overlap, so they are
            // one concentric knob (separate knobs sit at least two radii apart). Sizes may be equal:
            // the Zibo 737 stacks same-size hotspot cylinders along the knob axis.
            // Same-size knobs with the same cursor only merge when practically at the same spot
            // (variants of one knob); neighbouring audio-panel volume knobs have overlapping
            // oversized hotspots. Drag levers (reverse thrust etc.) never form knob pairs.
            auto knob_like = [](const ControlPart& p) {
                return p.kind == PartKind::Rotary && p.type != ManipType::DragRotate &&
                       p.type != ManipType::DragAxis && p.type != ManipType::DragAxisPix && p.type != ManipType::DragXY;
            };
            const bool sizes_differ = small.rotate_size > 0 && large.rotate_size > 0 &&
                                      small.rotate_size != large.rotate_size;
            const bool knob_pair = knob_like(large) && knob_like(small) && rs >= 0.3 * rl &&
                                   ((d < 1.25 * rl && (sizes_differ || rs <= 0.8 * rl)) || d < 0.5 * rl);
            const bool push_in_knob = large.kind == PartKind::Rotary && small.kind == PartKind::Push && d < rl;
            if (coincident || knob_pair || push_in_knob) parent[find(i)] = find(j);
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
    for (auto& c : out) {
        c.bounds = enclose(c.parts);
        c.visible = std::any_of(c.parts.begin(), c.parts.end(), [](const ControlPart& p) { return p.visible; });
    }
    return out;
}

namespace {
/// Visibility and bounds of a control from its parts (visible parts, or all if none is visible).
void refresh_control(Control& c) {
    std::vector<ControlPart> vis;
    for (const auto& p : c.parts)
        if (p.visible) vis.push_back(p);
    c.visible = !vis.empty();
    c.bounds = enclose(vis.empty() ? c.parts : vis);
}

void rebuild_dynamic_tris(Cockpit& cp) {
    cp.dynamic_tris.clear();
    cp.dynamic_ids.clear();
    for (const auto& [ci, pi] : cp.dynamic_parts) {
        const auto& part = cp.controls[static_cast<std::size_t>(ci)].parts[static_cast<std::size_t>(pi)];
        if (!part.visible) continue;
        for (const auto& t : part.posed) {
            cp.dynamic_tris.push_back(t);
            cp.dynamic_ids.push_back(encode_hotspot(static_cast<std::size_t>(ci), static_cast<std::size_t>(pi)));
        }
    }
}
} // namespace

void assign_roles(Control& c, ConcentricPrimary concentric) {
    c.outer = c.inner = c.primary = c.secondary = c.push = -1;
    std::vector<int> rotary;
    for (std::size_t i = 0; i < c.parts.size(); ++i)
        if (c.parts[i].kind == PartKind::Rotary) rotary.push_back(static_cast<int>(i));
    // Outer first: by cursor size (rotate_large > medium > small), then by radius.
    std::stable_sort(rotary.begin(), rotary.end(), [&](int a, int b) {
        const auto& pa = c.parts[static_cast<std::size_t>(a)];
        const auto& pb = c.parts[static_cast<std::size_t>(b)];
        if (pa.rotate_size != pb.rotate_size && pa.rotate_size > 0 && pb.rotate_size > 0)
            return pa.rotate_size > pb.rotate_size;
        return pa.bounds.radius > pb.bounds.radius;
    });
    if (!rotary.empty()) c.outer = rotary[0];
    // Inner = the first knob with a different function: aircraft with switchable panel variants
    // (Zibo 737 old/new MCP) have two parts with the same commands for each knob.
    auto same_function = [&](int a, int b) {
        const auto& sa = c.parts[static_cast<std::size_t>(a)].signature;
        return !sa.empty() && sa == c.parts[static_cast<std::size_t>(b)].signature;
    };
    for (std::size_t k = 1; k < rotary.size() && c.inner < 0; ++k)
        if (!same_function(rotary[k], rotary[0])) c.inner = rotary[k];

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
    for (std::size_t i = 0; i < cp.controls.size(); ++i)
        for (const auto& p : cp.controls[i].parts) out[i].insert(out[i].end(), p.posed.begin(), p.posed.end());
    return out;
}

const Manipulator& part_manip(const AircraftModel& model, const ControlPart& part) {
    static const Manipulator none;
    if (part.object < 0 || part.manip < 0) return none;
    return model.objects[static_cast<std::size_t>(part.object)].obj.manips[static_cast<std::size_t>(part.manip)];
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


namespace {
/// `values` with the profile's fixed dataref values ("dataref_values") taking precedence.
ValueFn with_overrides(const ValueFn& values, const std::map<std::string, double>& overrides) {
    if (overrides.empty()) return values;
    return [&values, &overrides](const DataRef& d) {
        const auto it = overrides.find(d.to_string());
        return it != overrides.end() ? it->second : values(d);
    };
}
} // namespace

Cockpit build_cockpit(const AircraftModel& model, const ValueFn& sim_values, const Settings& settings,
                      const Profile* profile) {
    Cockpit cp;
    if (profile) cp.value_overrides = profile->dataref_values;
    const ValueFn values = with_overrides(sim_values, cp.value_overrides);
    cp.cg_offset =
        Vec3{0, model.acf.cg_y_ft.value_or(0), model.acf.cg_z_ft.value_or(0)} * kFeetToMetres;
    if (model.acf.pilot_eye_ft) cp.pilot_eye = *model.acf.pilot_eye_ft * kFeetToMetres;
    else cp.warnings.emplace_back("no pilot eye point in the .acf; scene culling uses the origin");

    std::vector<ControlPart> parts;
    std::map<std::string, int> dyn_index; ///< DataRef::to_string() -> index into cp.dynamic_refs
    std::vector<Triangle> scene_tris;
    std::vector<std::uint32_t> scene_ids;
    // Profile "static_datarefs": geometry they move counts as static (posed at the current value).
    std::vector<std::string> static_names;
    if (profile)
        for (const auto& n : profile->static_datarefs) {
            const DataRef d = DataRef::parse(n);
            static_names.push_back(d.to_string());
            cp.static_refs.push_back(d);
            cp.static_ref_values.push_back(values(d));
            cp.static_ref_tris.push_back(0);
        }
    auto add_scene_ref = [&](const DataRef& d) {
        if (d.empty() || d.is_command) return;
        if (std::find(cp.scene_refs.begin(), cp.scene_refs.end(), d) == cp.scene_refs.end()) cp.scene_refs.push_back(d);
    };
    const double r2 = settings.scene_radius_m * settings.scene_radius_m;

    std::vector<std::pair<std::string, const AcfObject*>> seen; // duplicate attachment detection
    const bool uses_inside_flag = std::any_of(model.objects.begin(), model.objects.end(), [](const LoadedObject& o) {
        return (o.attachment.flags & kObjFlagInside) != 0;
    });
    for (std::size_t oi = 0; oi < model.objects.size(); ++oi) {
        const LoadedObject& lo = model.objects[oi];
        if (!lo.ok()) continue;
        // The same OBJ attached twice at the same place (the Zibo 737 attaches b738_cockpit.obj
        // twice with different lighting flags) would double every control: use it once.
        const auto& a = lo.attachment;
        const std::string key = lo.path.empty() ? a.file : lo.path.generic_string();
        const auto dup = std::find_if(seen.begin(), seen.end(), [&](const auto& s) {
            return s.first == key && s.second->offset_raw == a.offset_raw && s.second->psi == a.psi &&
                   s.second->the == a.the && s.second->phi == a.phi && s.second->hide_dataref == a.hide_dataref;
        });
        if (dup != seen.end()) {
            cp.warnings.push_back(std::format("object {} is attached twice at the same place; using it once", a.file));
            continue;
        }
        seen.emplace_back(key, &a);
        const Obj8& obj = lo.obj;
        const Mat4 xf = attachment_transform(lo.attachment);
        const bool hidden_object = object_hidden(lo.attachment, values);
        if (in_scene(lo.attachment, uses_inside_flag)) add_scene_ref(lo.attachment.hide_dataref);

        // Hotspots: every interactive manipulator, raw geometry per animation chain. Parts that
        // can move or be hidden later (dataref-driven chain or object hide dataref) are dynamic.
        std::vector<std::vector<PartBatch>> raw(obj.manips.size());
        for (const auto& b : obj.batches) {
            if (b.manip < 0 || b.lod != 0) continue;
            PartBatch pb{b.chain, {}};
            for (std::uint32_t k = b.offset; k + 2 < b.offset + b.count; k += 3)
                pb.raw.push_back({obj.vertices[obj.indices[k]], obj.vertices[obj.indices[k + 1]],
                                  obj.vertices[obj.indices[k + 2]]});
            raw[static_cast<std::size_t>(b.manip)].push_back(std::move(pb));
        }
        for (std::size_t mi = 0; mi < obj.manips.size(); ++mi) {
            const Manipulator& m = obj.manips[mi];
            if (!m.interactive() || raw[mi].empty()) continue;
            ControlPart part;
            part.object = static_cast<int>(oi);
            part.manip = static_cast<int>(mi);
            part.type = m.type;
            part.kind = part_kind(m.type, m.cursor);
            part.rotate_size = m.cursor.starts_with("rotate_large")    ? 3
                               : m.cursor.starts_with("rotate_medium") ? 2
                               : m.cursor.starts_with("rotate_small")  ? 1
                                                                       : 0;
            part.label = m.label();
            part.signature = manip_signature(m);
            part.object_file = lo.attachment.file;
            part.object_xf = xf;
            part.batches = std::move(raw[mi]);
            pose_part(part, obj, values, hidden_object);
            if (model.vrconfig)
                for (const auto& h : model.vrconfig->manips)
                    if (h.signature == part.signature) part.vr_hold = part.vr_hold || h.hold;
            if (part.bounds.radius > settings.max_control_radius_m) {
                cp.warnings.push_back(std::format("ignored large hotspot \"{}\" (r = {:.2f} m) in {}",
                                                  m.label(), part.bounds.radius, lo.attachment.file));
                continue;
            }
            auto add_ref = [&](const DataRef& d) {
                const auto [it, fresh] = dyn_index.try_emplace(d.to_string(), static_cast<int>(cp.dynamic_refs.size()));
                if (fresh) cp.dynamic_refs.push_back(d);
                if (std::find(part.refs.begin(), part.refs.end(), it->second) == part.refs.end())
                    part.refs.push_back(it->second);
            };
            if (!lo.attachment.hide_dataref.empty()) add_ref(lo.attachment.hide_dataref);
            for (const auto& b : part.batches)
                for (int op : obj.chains[static_cast<std::size_t>(b.chain)])
                    if (const auto& d = obj.anims[static_cast<std::size_t>(op)].dataref; !d.empty()) add_ref(d);
            parts.push_back(std::move(part));
        }

        // Scene: visible, non-manipulator geometry near the pilot; moving parts only if
        // settings.moving_parts_occlude. See-through objects are skipped so the gaze passes
        // through windows, dust and tint layers; exterior-only objects (wings, fuselage shell, pilot
        // figures) are skipped when the aircraft marks its interior objects.
        if (!in_scene(lo.attachment, uses_inside_flag)) continue;
        std::vector<ChainPose> poses(obj.chains.size());
        std::vector<int> state(obj.chains.size(), 0); // 0 unknown, 1 in scene, 2 moving, 3 hidden
        std::vector<int> scene_chain(obj.chains.size(), -1); // index in cp.scene_chains
        std::vector<std::vector<int>> chain_static(obj.chains.size());          // into static_names
        std::vector<std::vector<std::string>> chain_moving(obj.chains.size()); // moving datarefs
        auto near = [&](const Vec3& p) { return dot(p - cp.pilot_eye, p - cp.pilot_eye) <= r2; };
        for (const auto& b : obj.batches) {
            if (b.manip >= 0 || b.lod != 0 || b.draw_disabled) continue;
            const auto ci = static_cast<std::size_t>(b.chain);
            if (state[ci] == 0) {
                poses[ci] = evaluate_chain(obj, b.chain, values);
                // Hidden objects / chains stay out of the scene (recorded for the runtime check).
                state[ci] = (settings.moving_parts_occlude || !chain_moves(obj, b.chain, static_names))
                                ? (poses[ci].visible && !hidden_object ? 1 : 3)
                                : 2;
                // Datarefs that move this chain: static ones (refresh check) / moving ones (stats).
                for (int op : obj.chains[ci])
                    if (const AnimOp& anim = obj.anims[static_cast<std::size_t>(op)];
                        (anim.kind == AnimKind::Rotate || anim.kind == AnimKind::Translate) && !anim.dataref.empty()) {
                        const std::string name = anim.dataref.to_string();
                        const auto it = std::find(static_names.begin(), static_names.end(), name);
                        if (it != static_names.end()) chain_static[ci].push_back(static_cast<int>(it - static_names.begin()));
                        else chain_moving[ci].push_back(name);
                    }
                bool hideable = !lo.attachment.hide_dataref.empty();
                for (int op : obj.chains[ci])
                    if (const AnimOp& anim = obj.anims[static_cast<std::size_t>(op)];
                        (anim.kind == AnimKind::Hide || anim.kind == AnimKind::Show) && !anim.dataref.empty()) {
                        hideable = true;
                        add_scene_ref(anim.dataref);
                    }
                if (state[ci] != 2 && hideable) {
                    scene_chain[ci] = static_cast<int>(cp.scene_chains.size());
                    cp.scene_chains.push_back({static_cast<int>(oi), b.chain, state[ci] == 1, 0});
                }
            }
            if (state[ci] == 2 || !chain_static[ci].empty()) { // statistics / refresh check
                const Mat4 m = xf * poses[ci].transform;
                int n = 0;
                for (std::uint32_t k = b.offset; k + 2 < b.offset + b.count; k += 3)
                    if (near(m.transform_point(obj.vertices[obj.indices[k]]))) ++n;
                if (state[ci] == 2)
                    for (const auto& name : chain_moving[ci]) cp.moving_tris[name] += n;
                else
                    for (int si : chain_static[ci]) cp.static_ref_tris[static_cast<std::size_t>(si)] += n;
            }
            if (state[ci] == 2) continue;
            if (scene_chain[ci] >= 0) { // count near triangles, visible or not
                const Mat4 m = xf * poses[ci].transform;
                int n = 0;
                for (std::uint32_t k = b.offset; k + 2 < b.offset + b.count; k += 3)
                    if (near(m.transform_point(obj.vertices[obj.indices[k]]))) ++n;
                cp.scene_chains[static_cast<std::size_t>(scene_chain[ci])].tris += n;
            }
            if (state[ci] != 1) continue;
            const Mat4 m = xf * poses[ci].transform;
            for (std::uint32_t k = b.offset; k + 2 < b.offset + b.count; k += 3) {
                const Triangle t{m.transform_point(obj.vertices[obj.indices[k]]),
                                 m.transform_point(obj.vertices[obj.indices[k + 1]]),
                                 m.transform_point(obj.vertices[obj.indices[k + 2]])};
                if (near(t.a) || near(t.b) || near(t.c)) {
                    scene_tris.push_back(t);
                    scene_ids.push_back(static_cast<std::uint32_t>(oi));
                }
            }
        }
    }

    cp.controls = group_parts(std::move(parts));
    for (auto& c : cp.controls) assign_roles(c, settings.concentric_primary);

    if (profile) {
        cp.gaze_only_selected = profile->gaze_only_selected;
        cp.profile_entries = static_cast<int>(profile->entries.size());
        for (const auto& e : profile->entries) {
            if (e.add) continue; // creates its control below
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

    // Added controls (profile "add"): spheres of hotspot triangles, after the manipulator controls.
    if (profile)
        for (const auto& e : profile->entries) {
            if (!e.add) continue;
            const Vec3 at{e.add->at[0], e.add->at[1], e.add->at[2]};
            const double r = e.add->radius > 0 ? e.add->radius : settings.added_control_radius_m;
            ControlPart part;
            part.kind = PartKind::Push;
            part.label = e.label;
            part.signature = std::string(kAddedMatch);
            part.bounds = {at, r};
            part.posed = sphere_triangles(at, r);
            Control c;
            c.label = e.label;
            c.bounds = part.bounds;
            c.parts.push_back(std::move(part));
            c.push = 0;
            c.config = e.config;
            c.config.from_profile = true;
            c.added = *e.add;
            ++cp.profile_matched;
            cp.profile_ignored += c.config.ignore ? 1 : 0;
            cp.controls.push_back(std::move(c));
        }

    std::vector<Triangle> hot_tris;
    std::vector<std::uint32_t> hot_ids;
    for (std::size_t ci = 0; ci < cp.controls.size(); ++ci) {
        const auto& c = cp.controls[ci];
        if (c.parts.size() > 255) cp.warnings.emplace_back("control with more than 255 parts: " + c.label);
        if (c.config.ignore) continue; // not a gaze target
        for (std::size_t pi = 0; pi < c.parts.size() && pi < 256; ++pi) {
            const auto& part = c.parts[pi];
            if (part.dynamic()) {
                cp.dynamic_parts.emplace_back(static_cast<int>(ci), static_cast<int>(pi));
                continue;
            }
            if (!part.visible) continue;
            for (const auto& t : part.posed) {
                hot_tris.push_back(t);
                hot_ids.push_back(encode_hotspot(ci, pi));
            }
        }
    }
    cp.hotspots = TriangleBvh(std::move(hot_tris), std::move(hot_ids));
    cp.dynamic_values.resize(cp.dynamic_refs.size());
    for (std::size_t i = 0; i < cp.dynamic_refs.size(); ++i) cp.dynamic_values[i] = values(cp.dynamic_refs[i]);
    rebuild_dynamic_tris(cp);
    cp.scene = TriangleBvh(std::move(scene_tris), std::move(scene_ids));
    compute_groups(cp, model);
    apply_groups(cp, profile ? profile->group_names : std::map<std::string, std::string>{});
    for (std::size_t i = 0; i < cp.dynamic_refs.size(); ++i)
        if (const auto it = cp.value_overrides.find(cp.dynamic_refs[i].to_string()); it != cp.value_overrides.end())
            cp.dynamic_overrides.emplace_back(i, it->second);
    return cp;
}

int scene_visibility_changes(const Cockpit& cp, const AircraftModel& model, const ValueFn& sim_values) {
    const ValueFn values = with_overrides(sim_values, cp.value_overrides);
    int changed = 0;
    for (const auto& sc : cp.scene_chains) {
        const LoadedObject& lo = model.objects[static_cast<std::size_t>(sc.object)];
        const bool visible = !object_hidden(lo.attachment, values) && evaluate_chain(lo.obj, sc.chain, values).visible;
        if (visible != sc.visible) changed += sc.tris;
    }
    for (std::size_t i = 0; i < cp.static_refs.size(); ++i) // static_datarefs that moved after all
        if (std::abs(values(cp.static_refs[i]) - cp.static_ref_values[i]) > 1e-6) changed += cp.static_ref_tris[i];
    return changed;
}

bool update_dynamic(Cockpit& cp, const AircraftModel& model, const std::vector<double>& sim_values) {
    if (sim_values.size() != cp.dynamic_refs.size()) return false;
    std::vector<double> values = sim_values;
    for (const auto& [i, v] : cp.dynamic_overrides) values[i] = v;
    std::vector<char> changed(values.size(), 0);
    bool any = false;
    for (std::size_t i = 0; i < values.size(); ++i)
        if (std::abs(values[i] - cp.dynamic_values[i]) > 1e-6) changed[i] = any = true;
    if (!any) return false;
    cp.dynamic_values = values;

    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < cp.dynamic_refs.size(); ++i) index.emplace(cp.dynamic_refs[i].to_string(), i);
    const ValueFn value = [&](const DataRef& d) {
        const auto it = index.find(d.to_string());
        return it == index.end() ? 0.0 : values[it->second];
    };
    std::vector<int> touched;
    for (const auto& [ci, pi] : cp.dynamic_parts) {
        auto& part = cp.controls[static_cast<std::size_t>(ci)].parts[static_cast<std::size_t>(pi)];
        if (std::none_of(part.refs.begin(), part.refs.end(), [&](int r) { return changed[static_cast<std::size_t>(r)]; }))
            continue;
        const LoadedObject& lo = model.objects[static_cast<std::size_t>(part.object)];
        pose_part(part, lo.obj, value, object_hidden(lo.attachment, value));
        if (std::find(touched.begin(), touched.end(), ci) == touched.end()) touched.push_back(ci);
    }
    for (int ci : touched) refresh_control(cp.controls[static_cast<std::size_t>(ci)]);
    rebuild_dynamic_tris(cp);
    return true;
}

std::vector<AnimatedGroup> highlight_groups(const Cockpit& cp, const AircraftModel& model, std::size_t control,
                                            double factor, double extra) {
    std::vector<AnimatedGroup> out;
    const Control& c = cp.controls[control];
    for (const auto& part : c.parts) {
        if (part.object < 0) { // added control: its sphere, already in the cockpit frame
            AnimatedGroup g;
            g.tris = inflate(part.posed, part.bounds.center, factor, extra);
            out.push_back(std::move(g));
            continue;
        }
        const LoadedObject& lo = model.objects[static_cast<std::size_t>(part.object)];
        const AcfObject& a = lo.attachment;
        // Outermost first: the object's attachment transform and hide dataref, then the chain.
        std::vector<AnimOp> prefix;
        if (a.offset_raw != Vec3{}) {
            AnimOp t;
            t.kind = AnimKind::Translate;
            t.key_offsets = {a.offset_raw * kFeetToMetres, a.offset_raw * kFeetToMetres};
            t.key_values = {0, 0};
            prefix.push_back(t);
        }
        auto static_rotate = [&](Vec3 axis, double deg) {
            if (deg == 0) return;
            AnimOp r;
            r.kind = AnimKind::Rotate;
            r.axis = axis;
            r.key_angles = {deg, deg};
            r.key_values = {0, 0};
            prefix.push_back(r);
        };
        static_rotate({0, 1, 0}, -a.psi);
        static_rotate({1, 0, 0}, a.the);
        static_rotate({0, 0, 1}, -a.phi);
        if (!a.hide_dataref.empty()) { // hidden when the value is not 0
            AnimOp h;
            h.kind = AnimKind::Hide;
            h.dataref = a.hide_dataref;
            h.range_lo = -1e9;
            h.range_hi = -1e-6;
            prefix.push_back(h);
            h.range_lo = 1e-6;
            h.range_hi = 1e9;
            prefix.push_back(h);
        }
        for (const auto& b : part.batches) {
            if (b.raw.empty()) continue;
            AnimatedGroup g;
            g.chain = prefix;
            for (int op : lo.obj.chains[static_cast<std::size_t>(b.chain)])
                g.chain.push_back(lo.obj.anims[static_cast<std::size_t>(op)]);
            g.tris = inflate(b.raw, bounds_of(b.raw).center, factor, extra);
            out.push_back(std::move(g));
        }
    }
    return out;
}

} // namespace vrknob
