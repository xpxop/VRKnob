// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/acf.h"

#include "text_util.h"

#include <algorithm>
#include <format>
#include <map>

namespace vrknob {

using detail::parse_double;
using detail::parse_int;
using detail::split_ws;
using detail::trim;

std::optional<ParseError> parse_acf(std::string_view text, Acf& out) {
    out = Acf{};
    std::map<int, AcfObject> objects;
    double pe[3] = {0, 0, 0};
    int pe_found = 0;
    int line_no = 0;
    int header = 0;
    std::optional<ParseError> err;

    detail::for_each_line(text, [&](std::string_view raw) {
        ++line_no;
        if (err) return;
        const std::string_view line = trim(raw);
        if (line.empty()) return;
        if (header < 3) { // "I"/"A", "1200 Version", "ACF"
            if (header == 0 && line != "I" && line != "A") err = ParseError{"not an ACF file", line_no};
            if (header == 1) {
                const auto t = split_ws(line);
                if (auto v = parse_int(t[0])) out.version = static_cast<int>(*v);
            }
            if (header == 2 && line != "ACF") err = ParseError{"not an ACF file", line_no};
            ++header;
            return;
        }
        if (!line.starts_with("P ")) return;

        // "P <key> <value...>" -- the value may contain spaces (file names).
        std::string_view rest = trim(line.substr(2));
        const auto sp = rest.find_first_of(" \t");
        const std::string_view key = rest.substr(0, sp);
        const std::string_view value = sp == std::string_view::npos ? "" : trim(rest.substr(sp));

        if (key.starts_with("_obja/")) {
            std::string_view k = key.substr(6);
            const auto slash = k.find('/');
            if (slash == std::string_view::npos) return; // "_obja/count"
            auto idx = parse_int(k.substr(0, slash));
            if (!idx) return;
            const std::string_view field = k.substr(slash + 1);
            AcfObject& o = objects[static_cast<int>(*idx)];
            o.index = static_cast<int>(*idx);
            const double d = parse_double(value).value_or(0.0);
            if (field == "_v10_att_file_stl") o.file = std::string(value);
            else if (field == "_v10_att_x_acf_prt_ref") o.offset_raw.x = d;
            else if (field == "_v10_att_y_acf_prt_ref") o.offset_raw.y = d;
            else if (field == "_v10_att_z_acf_prt_ref") o.offset_raw.z = d;
            else if (field == "_v10_att_psi_ref") o.psi = d;
            else if (field == "_v10_att_the_ref") o.the = d;
            else if (field == "_v10_att_phi_ref") o.phi = d;
            else if (field == "_obj_flags") o.flags = parse_int(value).value_or(0);
            else if (field == "_obj_hide_dataref") o.hide_dataref = DataRef::parse(value);
            else if (field == "_v10_att_body") o.body = static_cast<int>(d);
            else if (field == "_v10_att_gear") o.gear = static_cast<int>(d);
            else if (field == "_v10_att_wing") o.wing = static_cast<int>(d);
            return;
        }
        if (key.starts_with("acf/_pe_xyz/") && key.size() == 13) {
            const int i = key.back() - '0';
            if (i >= 0 && i < 3) {
                if (auto v = parse_double(value)) {
                    pe[i] = *v;
                    ++pe_found;
                }
            }
            return;
        }
        if (key == "acf/_studio") out.identity.studio = std::string(value);
        else if (key == "acf/_author") out.identity.author = std::string(value);
        else if (key == "acf/_name") out.identity.name = std::string(value);
        else if (key == "acf/_cgY") out.cg_y_ft = parse_double(value);
        else if (key == "acf/_cgZ") out.cg_z_ft = parse_double(value);
    });
    if (err) return err;
    if (header < 3) return ParseError{"truncated ACF header", line_no};

    for (auto& [idx, o] : objects) out.objects.push_back(std::move(o));
    if (pe_found == 3) out.pilot_eye_ft = Vec3{pe[0], pe[1], pe[2]};
    return std::nullopt;
}

} // namespace vrknob
