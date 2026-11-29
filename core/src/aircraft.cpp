// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/aircraft.h"

#include "vrknob/paths.h"

#include <format>

namespace vrknob {

std::size_t AircraftModel::manipulator_count() const {
    std::size_t n = 0;
    for (const auto& o : objects) n += o.obj.manips.size();
    return n;
}

std::optional<std::string> load_aircraft(const std::filesystem::path& acf_path, AircraftModel& out) {
    out = AircraftModel{};
    out.acf_path = acf_path;
    auto text = read_text_file(acf_path);
    if (!text) return std::format("cannot read {}", acf_path.string());
    if (auto err = parse_acf(*text, out.acf))
        return std::format("{}:{}: {}", acf_path.string(), err->line, err->message);

    // VR configuration next to the .acf (case-insensitive lookup, like the objects).
    if (auto vr = resolve_path(acf_path.parent_path(), acf_path.stem().string() + "_vrconfig.txt")) {
        if (auto vtext = read_text_file(*vr)) {
            VrConfig cfg;
            if (parse_vrconfig(*vtext, cfg, out.warnings)) out.vrconfig = std::move(cfg);
            else out.warnings.push_back(vr->filename().string() + ": not a VRCONFIG file");
        }
    }

    // Attached object paths are relative to <aircraft folder>/objects/.
    const auto objects_dir = acf_path.parent_path() / "objects";
    for (const auto& att : out.acf.objects) {
        LoadedObject lo;
        lo.attachment = att;
        if (att.file.empty()) {
            lo.error = "no file name";
        } else if (auto p = resolve_path(objects_dir, att.file)) {
            lo.path = *p;
            if (auto obj_text = read_text_file(*p)) {
                if (auto err = parse_obj8(*obj_text, lo.obj))
                    lo.error = std::format("line {}: {}", err->line, err->message);
            } else {
                lo.error = "cannot read file";
            }
        } else {
            lo.error = "file not found";
        }
        out.objects.push_back(std::move(lo));
    }
    return std::nullopt;
}

} // namespace vrknob
