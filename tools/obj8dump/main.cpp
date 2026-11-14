// obj8dump: print the manipulators of an aircraft (.acf) or a single OBJ8 file.
//
//   obj8dump <aircraft.acf | object.obj> [--summary] [--objects]
//
// Coordinates are in the OBJ frame (metres, rest pose with all datarefs = 0).

#include "vrknob/aircraft.h"
#include "vrknob/obj8.h"
#include "vrknob/paths.h"

#include <cstdio>
#include <filesystem>
#include <format>
#include <map>
#include <string>
#include <string_view>

using namespace vrknob;

namespace {

void print(const std::string& s) { std::fputs(s.c_str(), stdout); }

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

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <aircraft.acf | object.obj> [--summary] [--objects]\n", argv[0]);
        return 2;
    }
    const std::filesystem::path path = argv[1];
    bool summary = false, list_objects = false;
    for (int i = 2; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--summary") summary = true;
        else if (a == "--objects") list_objects = true;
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
