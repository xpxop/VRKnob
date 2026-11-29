// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Parser for the parts of an X-Plane .acf (text "P key value" properties) VRKnob needs:
// the attached-object list (_obja), the pilot eye point and the CG reference.

#include "vrknob/math.h"
#include "vrknob/obj8.h" // DataRef, ParseError

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vrknob {

/// One "misc object" attached to the aircraft (P _obja/N/...).
struct AcfObject {
    int index = -1;
    std::string file;   ///< _v10_att_file_stl, relative to <aircraft>/objects/, may contain ".."
    /// _v10_att_{x,y,z}_acf_prt_ref: offset from the aircraft reference point, raw file units.
    /// [verify] units (believed to be feet); all zero for the Laminar C172.
    Vec3 offset_raw;
    double psi = 0, the = 0, phi = 0; ///< _v10_att_*_ref, degrees
    long long flags = 0;              ///< _obj_flags (bit meanings not yet decoded)
    DataRef hide_dataref;             ///< _obj_hide_dataref: object hidden when non-zero [verify]
    int body = -1, gear = -1, wing = -1;
};

/// Who made the aircraft (acf/_studio, acf/_author, acf/_name). The .acf file name alone is not
/// unique (two developers may both ship an "a321.acf"); profiles record studio and author and are
/// used only for a matching aircraft.
struct AircraftIdentity {
    std::string studio, author, name;
    [[nodiscard]] bool empty() const { return studio.empty() && author.empty() && name.empty(); }
};

struct Acf {
    int version = 0;                     ///< e.g. 1200
    AircraftIdentity identity;
    std::vector<AcfObject> objects;      ///< in _obja index order
    std::optional<Vec3> pilot_eye_ft;    ///< acf/_pe_xyz (feet)
    std::optional<double> cg_y_ft, cg_z_ft; ///< acf/_cgY, acf/_cgZ (feet)
};

/// Parses .acf text. Returns std::nullopt on success.
std::optional<ParseError> parse_acf(std::string_view text, Acf& out);

} // namespace vrknob
