// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// obj8dump: print the manipulators of an aircraft (.acf) or a single OBJ8 file.
//
//   obj8dump <aircraft.acf | object.obj> [--summary] [--objects]
//   obj8dump <aircraft.acf> --controls                     controls as VRKnob groups them
//   obj8dump <aircraft.acf> --gaze x y z psi the           resolve one gaze sample
//            (x y z psi the = sim/graphics/view/pilots_head_*, as logged by the plugin)
//   obj8dump <aircraft.acf> --profile-template              print a profile template (JSON)
//   obj8dump <aircraft.acf> --selftest                      aim from the pilot eye at every visible control
//   obj8dump <aircraft.acf> --explain N                     what the ray from the pilot eye to control N hits
//   obj8dump <aircraft.acf> --highlight N                   print the generated highlight OBJ of control N
//   obj8dump <aircraft.acf> --groups                        control list groups (Area | Side | Name) and members
//   add --profile <file.json> to --controls / --gaze to apply a profile
//   add --snapshot <file> (written by vrknob/snapshot in the sim) to use the sim's dataref values;
//            its head pose is used as --gaze unless one is given
//
// Coordinates are in the OBJ frame (metres, rest pose with all datarefs = 0).

#include "vrknob/actuator.h"
#include "vrknob/aircraft.h"
#include "vrknob/cockpit.h"
#include "vrknob/raycast.h"
#include "vrknob/resolver.h"
#include "vrknob/profile.h"
#include "vrknob/obj8.h"
#include "vrknob/paths.h"
#include "vrknob/snapshot.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>

using namespace vrknob;

namespace {

void print(const std::string& s) { std::fputs(s.c_str(), stdout); }
bool g_groups = false; ///< --groups
ValueFn g_values = zero_value; // --snapshot

std::string bindings(const Manipulator& m) {
    std::string s;
    for (const auto& c : m.commands) s += (s.empty() ? "" : " ") + c;
    for (const auto& d : m.datarefs) s += (s.empty() ? "" : " ") + d.to_string();
    return s;
}

std::string params(const Manipulator& m) {
    std::string s;
    for (double p : m.params) s += std::format("{}{:g}", s.empty() ? "" : " ", p);
    return s;
}

void dump_object(const std::string& title, const Obj8& obj, bool summary,
                 std::map<std::string, int>& type_counts) {
    const auto geo = build_manip_geometry(obj, zero_value);
    print(std::format("== {}: {} vertices, {} triangles, {} batches, {} anims, {} manipulators "
                      "({} ATTR_manip lines)\n",
                      title, obj.vertices.size(), obj.indices.size() / 3, obj.batches.size(),
                      obj.anims.size(), obj.manips.size(), obj.manip_lines));
    for (const auto& w : obj.warnings) print(std::format("   warning: {}\n", w));
    for (std::size_t i = 0; i < obj.manips.size(); ++i) {
        const Manipulator& m = obj.manips[i];
        ++type_counts[m.type_name];
        if (summary) continue;
        const ManipGeometry& g = geo[i];
        std::string extra;
        if (m.wheel_delta) extra += std::format(" wheel={:g}", *m.wheel_delta);
        if (!m.keyframes.empty()) extra += std::format(" keyframes={}", m.keyframes.size());
        if (!m.detents.empty()) extra += std::format(" detents={}", m.detents.size());
        print(std::format("  #{:<3} L{:<5} {:<26} {:<14} [{}] {{{}}}{}\n"
                          "        \"{}\"  tris={} center=({:.4f}, {:.4f}, {:.4f}) r={:.4f}{}\n",
                          i, m.line, m.type_name, m.cursor, bindings(m), params(m), extra,
                          m.label(), g.triangles.size(), g.bounds.center.x, g.bounds.center.y,
                          g.bounds.center.z, g.bounds.radius, g.visible ? "" : " (hidden)"));
    }
}

const char* kind_name(PartKind k) {
    switch (k) {
    case PartKind::Rotary: return "rotary";
    case PartKind::Push: return "push";
    case PartKind::Switch: return "switch";
    default: return "other";
    }
}

int dump_controls(const AircraftModel& model, const double* gaze, const Profile* profile, bool tmpl, int highlight,
                  bool selftest, int explain) {
    const Settings settings;
    const auto t0 = std::chrono::steady_clock::now();
    const Cockpit cp = build_cockpit(model, g_values, settings, profile);
    if (explain >= 0 && static_cast<std::size_t>(explain) < cp.controls.size()) {
        const Control& c = cp.controls[static_cast<std::size_t>(explain)];
        const Vec3 to = c.bounds.center - cp.pilot_eye;
        const Ray ray{cp.pilot_eye, normalize(to)};
        print(std::format("control #{} \"{}\": centre {:.3f} m away, r = {:.3f} m, visible {}\n", explain, c.label,
                          length(to), c.bounds.radius, c.visible));
        {
            // Head pose that looks from the pilot eye at the control centre (for sim-test scripts).
            const Vec3 head = cp.pilot_eye - cp.cg_offset;
            double psi = rad_to_deg(std::atan2(to.x, -to.z));
            if (psi < 0) psi += 360.0;
            const double the = rad_to_deg(std::asin(to.y / length(to)));
            print(std::format("  aim pose (pilots_head_x y z psi the): {:.4f} {:.4f} {:.4f} {:.4f} {:.4f}\n", head.x,
                              head.y, head.z, psi, the));
        }
        if (auto h = cp.scene.raycast(ray))
            print(std::format("  scene hit at {:.3f} m (object #{} {})\n", h->t, h->id,
                              model.objects[h->id].attachment.file));
        else
            print("  no scene hit\n");
        for (std::size_t pi = 0; pi < c.parts.size(); ++pi) {
            const auto& p = c.parts[pi];
            std::optional<double> best;
            for (const auto& t : p.posed)
                if (auto d = intersect(ray, t); d && (!best || *d < *best)) best = d;
            print(std::format("  part {} \"{}\" {}{}: {}\n", pi, p.label, p.dynamic() ? "dynamic" : "static",
                              p.visible ? "" : " HIDDEN", best ? std::format("hit at {:.3f} m", *best) : "no hit"));
        }
        TargetResolver r(cp, settings);
        const GazeResult g = r.resolve(ray);
        print(std::format("  resolver: #{} {} (occlusion tolerance {:.3f} m)\n", g.control, g.direct ? "direct" : "cone",
                          settings.occlusion_tolerance_m));
        return 0;
    }
    if (g_groups) {
        // Control list groups (core/groups.h): title, size, members.
        for (const auto& g : cp.groups) {
            std::string names;
            for (std::size_t k = 0; k < g.controls.size() && k < 6; ++k)
                names += (k ? ", " : "") + cp.controls[static_cast<std::size_t>(g.controls[k])].label;
            print(std::format("{:<52} {:>3}  {}{}\n", g.title(), g.controls.size(), names, g.controls.size() > 6 ? ", ..." : ""));
        }
        print(std::format("{} groups for {} controls\n", cp.groups.size(), cp.controls.size()));
        return 0;
    }
    if (selftest) {
        TargetResolver r(cp, settings);
        int visible = 0, ok = 0;
        std::string fails;
        const auto t1 = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < cp.controls.size(); ++i) {
            const Control& c = cp.controls[i];
            if (!c.visible || !responds(c.config, cp.gaze_only_selected, TargetedBy::Gaze)) continue;
            ++visible;
            r.reset();
            const GazeResult g = r.resolve({cp.pilot_eye, normalize(c.bounds.center - cp.pilot_eye)});
            if (g.control == static_cast<int>(i)) ++ok;
            else
                fails += std::format("  #{} \"{}\" -> {}\n", i, c.label,
                                     g.control < 0 ? std::string("nothing")
                                                   : "#" + std::to_string(g.control) + " \"" +
                                                         cp.controls[static_cast<std::size_t>(g.control)].label + "\"");
        }
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t1).count() /
                          std::max(visible, 1);
        print(std::format("selftest: {} of {} visible controls picked from the pilot eye ({:.0f} us per resolve)\n{}",
                          ok, visible, us, fails));
        return 0;
    }
    if (highlight >= 0) {
        if (static_cast<std::size_t>(highlight) >= cp.controls.size()) return 1;
        print(make_obj8_animated(highlight_groups(cp, model, static_cast<std::size_t>(highlight), 1.1, 0.002),
                                 {UV{0.375, 0.875}, UV{0.625, 0.875}}, "palette.png", "vrknob/overlay/variant"));
        return 0;
    }
    if (tmpl) {
        print(profile_template(cp, model, model.acf_path.filename().string()));
        return 0;
    }
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    for (const auto& w : cp.warnings) print(std::format("warning: {}\n", w));
    print(std::format("{} controls ({} visible), {} static + {} dynamic hotspot triangles, {} scene triangles "
                      "(built in {:.0f} ms); {} dynamic parts driven by {} datarefs/commands\n",
                      cp.controls.size(),
                      std::count_if(cp.controls.begin(), cp.controls.end(), [](const Control& c) { return c.visible; }),
                      cp.hotspots.size(), cp.dynamic_tris.size(), cp.scene.size(), ms, cp.dynamic_parts.size(),
                      cp.dynamic_refs.size()));
    if (!cp.scene_chains.empty()) {
        int tris = 0, hidden = 0;
        for (const auto& sc : cp.scene_chains) {
            tris += sc.tris;
            if (!sc.visible) hidden += sc.tris;
        }
        std::string names;
        for (std::size_t k = 0; k < cp.scene_refs.size() && k < 10; ++k)
            names += (k ? ", " : "") + cp.scene_refs[k].to_string();
        print(std::format("scene: {} hideable chains, {} triangles near the pilot ({} hidden now), driven by {} "
                          "datarefs: {}{}\n",
                          cp.scene_chains.size(), tris, hidden, cp.scene_refs.size(), names,
                          cp.scene_refs.size() > 10 ? ", ..." : ""));
    }
    for (const auto& [k, v] : cp.value_overrides) print(std::format("profile fixes {} = {:g}\n", k, v));
    for (std::size_t i = 0; i < cp.static_refs.size(); ++i)
        print(std::format("profile static: {} ({} nearby triangles in the scene)\n", cp.static_refs[i].to_string(),
                          cp.static_ref_tris[i]));
    if (!cp.moving_tris.empty()) { // geometry left out as moving: big ones may be panels ("static_datarefs")
        std::vector<std::pair<int, std::string>> top;
        for (const auto& [k, n] : cp.moving_tris) top.emplace_back(n, k);
        std::sort(top.rbegin(), top.rend());
        std::string list;
        for (std::size_t k = 0; k < top.size() && k < 6; ++k)
            list += std::format("{}{} ({})", k ? ", " : "", top[k].second, top[k].first);
        print(std::format("moving geometry near the pilot (not in the scene), by dataref: {}\n", list));
    }
    if (profile)
        print(std::format("profile: {} entries, {} controls configured, {} ignored\n", cp.profile_entries,
                          cp.profile_matched, cp.profile_ignored));
    if (gaze) {
        TargetResolver resolver(cp, settings);
        const Ray ray = gaze_ray({gaze[0], gaze[1], gaze[2]}, gaze[3], gaze[4], cp.cg_offset);
        const GazeResult r = resolver.resolve(ray);
        if (r.control < 0) print("gaze: no control in focus\n");
        else
            print(std::format("gaze: control #{} \"{}\" {} part={} angle={:.2f}\n", r.control,
                              cp.controls[static_cast<std::size_t>(r.control)].label,
                              r.direct ? "direct" : "cone", r.part, r.angle_deg));
        if (r.hit)
            print(std::format("gaze hit at ({:.4f}, {:.4f}, {:.4f}), {:.3f} m\n", r.hit->x, r.hit->y,
                              r.hit->z, r.hit_distance));
        if (auto h = cp.scene.raycast(ray))
            print(std::format("scene hit at {:.3f} m: object #{} {}\n", h->t, h->id,
                              model.objects[h->id].attachment.file));
        return 0;
    }
    for (std::size_t i = 0; i < cp.controls.size(); ++i) {
        const Control& c = cp.controls[i];
        std::string cfg;
        if (c.config.ignore) cfg += " IGNORED";
        else {
            if (!responds(c.config, cp.gaze_only_selected, TargetedBy::Gaze)) cfg += " GAZE-OFF";
            if (!responds(c.config, cp.gaze_only_selected, TargetedBy::Hands)) cfg += " HANDS-OFF";
        }
        if (c.config.gaze_size > 1) cfg += std::format(" gaze_size={:g}", c.config.gaze_size);
        if (c.config.hand_size > 1) cfg += std::format(" hand_size={:g}", c.config.hand_size);
        if (!c.visible) cfg += " HIDDEN";
        for (const auto& part : c.parts)
            if (part.dynamic()) {
                cfg += " dynamic(";
                for (std::size_t r = 0; r < part.refs.size(); ++r)
                    cfg += (r ? " " : "") + cp.dynamic_refs[static_cast<std::size_t>(part.refs[r])].to_string();
                cfg += ")";
            }
        if (c.config.invert) cfg += " inverted";
        if (c.config.step > 0) cfg += std::format(" step={:g}", c.config.step);
        for (std::size_t k = 0; k < c.config.inputs.size(); ++k)
            if (c.config.inputs[k].kind != InputBinding::Kind::Default) cfg += std::format(" {}=custom", kInputSlotNames[k]);
        print(std::format("#{:<3} \"{}\" center=({:.4f}, {:.4f}, {:.4f}) r={:.4f} primary={} "
                          "secondary={} push={}{}\n",
                          i, c.label, c.bounds.center.x, c.bounds.center.y, c.bounds.center.z,
                          c.bounds.radius, c.primary, c.secondary, c.push, cfg));
        if (c.parts.size() < 2) continue;
        for (std::size_t p = 0; p < c.parts.size(); ++p) {
            const auto& part = c.parts[p];
            print(std::format("       part {} {:<7} {:<26} r={:.4f} \"{}\"\n", p, kind_name(part.kind),
                              std::string(to_string(part.type)), part.bounds.radius, part.label));
        }
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <aircraft.acf | object.obj> [--summary] [--objects]\n", argv[0]);
        return 2;
    }
    const std::filesystem::path path = argv[1];
    bool summary = false, list_objects = false, controls = false, tmpl = false;
    int highlight = -1;
    bool selftest = false;
    int explain = -1;
    std::optional<Profile> profile;
    double gaze[5] = {};
    bool have_gaze = false, snapshot_gaze = false;
    for (int i = 2; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--summary") summary = true;
        else if (a == "--objects") list_objects = true;
        else if (a == "--controls") controls = true;
        else if (a == "--profile-template") tmpl = controls = true;
        else if (a == "--selftest") selftest = controls = true;
        else if (a == "--groups") g_groups = controls = true;
        else if (a == "--explain" && i + 1 < argc) {
            explain = std::atoi(argv[++i]);
            controls = true;
        }
        else if (a == "--highlight" && i + 1 < argc) {
            highlight = std::atoi(argv[++i]);
            controls = true;
        }
        else if (a == "--profile" && i + 1 < argc) {
            auto text = read_text_file(argv[++i]);
            std::vector<std::string> warnings;
            profile.emplace();
            if (!text || !parse_profile(*text, *profile, warnings)) {
                std::fprintf(stderr, "error: cannot read profile %s\n", argv[i]);
                return 1;
            }
            for (const auto& w : warnings) std::fprintf(stderr, "profile warning: %s\n", w.c_str());
        }
        else if (a == "--gaze" && i + 5 < argc) {
            for (double& g : gaze) g = std::strtod(argv[++i], nullptr);
            have_gaze = controls = true;
        }
        else if (a == "--snapshot" && i + 1 < argc) {
            const auto text = read_text_file(argv[++i]);
            if (!text) {
                std::fprintf(stderr, "error: cannot read snapshot %s\n", argv[i]);
                return 1;
            }
            std::vector<std::string> warnings;
            const Snapshot snap = parse_snapshot(*text, warnings);
            for (const auto& w : warnings) std::fprintf(stderr, "snapshot warning: %s\n", w.c_str());
            std::fprintf(stderr, "snapshot: VRKnob %s, %zu values, %zu missing\n", snap.version.c_str(),
                         snap.values.size(), snap.missing.size());
            g_values = snapshot_values(snap);
            controls = true;
            if (snap.head && !have_gaze) {
                for (int k = 0; k < 5; ++k) gaze[k] = (*snap.head)[static_cast<std::size_t>(k)];
                if (snap.gaze) { // eye tracking: the eyes' direction from the head position
                    gaze[3] = (*snap.gaze)[0];
                    gaze[4] = (*snap.gaze)[1];
                    std::fprintf(stderr, "snapshot: gaze from the eyes (psi %.2f, the %.2f)\n", gaze[3], gaze[4]);
                }
                snapshot_gaze = true;
            }
        }
    }

    std::map<std::string, int> type_counts;
    std::size_t total = 0;
    int manip_lines = 0;

    if (path.extension() == ".acf") {
        AircraftModel model;
        if (auto err = load_aircraft(path, model)) {
            std::fprintf(stderr, "error: %s\n", err->c_str());
            return 1;
        }
        {
            const AircraftIdentity& id = model.acf.identity;
            std::fprintf(stderr, "aircraft: \"%s\" by %s / %s\n", id.name.c_str(), id.studio.c_str(), id.author.c_str());
            if (profile && profile->aircraft && !identity_matches(*profile->aircraft, id))
                std::fprintf(stderr, "profile warning: made for \"%s\" by %s / %s; VRKnob would skip it for this aircraft\n",
                             profile->aircraft->name.c_str(), profile->aircraft->studio.c_str(),
                             profile->aircraft->author.c_str());
        }
        // A snapshot's head pose is used only when nothing else was asked for.
        const bool use_gaze = have_gaze || (snapshot_gaze && !selftest && explain < 0 && highlight < 0 && !tmpl && !g_groups);
        if (controls) return dump_controls(model, use_gaze ? gaze : nullptr, profile ? &*profile : nullptr, tmpl, highlight, selftest, explain);
        print(std::format("aircraft {} (ACF {}), {} attached objects\n", path.filename().string(),
                          model.acf.version, model.objects.size()));
        if (model.acf.pilot_eye_ft) {
            const Vec3 p = *model.acf.pilot_eye_ft;
            print(std::format("pilot eye (_pe_xyz, ft): ({:g}, {:g}, {:g})\n", p.x, p.y, p.z));
        }
        for (const auto& o : model.objects) {
            const auto& a = o.attachment;
            if (list_objects || !o.ok()) {
                print(std::format("  obja/{:<3} flags={:<6} hide=[{}] off=({:g},{:g},{:g}) {} {}\n",
                                  a.index, a.flags, a.hide_dataref.to_string(), a.offset_raw.x,
                                  a.offset_raw.y, a.offset_raw.z, a.file,
                                  o.ok() ? "" : "ERROR: " + o.error));
            }
            if (!o.ok() || o.obj.manips.empty()) continue;
            if (a.offset_raw != Vec3{} || a.psi != 0 || a.the != 0 || a.phi != 0)
                print("   note: object has a non-zero offset/rotation, not applied to coordinates\n");
            dump_object(std::format("obja/{} {}", a.index, a.file), o.obj, summary, type_counts);
            manip_lines += o.obj.manip_lines;
        }
        total = model.manipulator_count();
    } else {
        auto text = read_text_file(path);
        if (!text) {
            std::fprintf(stderr, "error: cannot read %s\n", path.string().c_str());
            return 1;
        }
        Obj8 obj;
        if (auto err = parse_obj8(*text, obj)) {
            std::fprintf(stderr, "error: line %d: %s\n", err->line, err->message.c_str());
            return 1;
        }
        dump_object(path.filename().string(), obj, summary, type_counts);
        total = obj.manips.size();
        manip_lines = obj.manip_lines;
    }

    print(std::format("\n{} manipulators ({} ATTR_manip lines) by type:\n", total, manip_lines));
    for (const auto& [type, n] : type_counts) print(std::format("  {:<28} {}\n", type, n));
    return 0;
}
