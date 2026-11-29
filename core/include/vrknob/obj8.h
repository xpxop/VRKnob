// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Parser for X-Plane OBJ8 files, limited to what VRKnob needs:
// vertex positions, indices, TRIS batches, the ANIM_* hierarchy and ATTR_manip_* state.
// Pure C++ (no XPLM) so it can be unit-tested and used offline (tools/obj8dump).

#include "vrknob/math.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vrknob {

/// A dataref or command reference as written in an OBJ: "sim/foo", "sim/foo[3]", "CMND=sim/bar".
struct DataRef {
    std::string name;        ///< without "[idx]" and without "CMND="
    int index = -1;          ///< array index, or -1
    bool is_command = false; ///< "CMND=" prefix: value is the command's pressed state (0/1)

    /// Parses a token; "none", "no_ref" and empty tokens give an empty DataRef.
    static DataRef parse(std::string_view token);
    [[nodiscard]] bool empty() const { return name.empty(); }
    [[nodiscard]] std::string to_string() const;
    bool operator==(const DataRef&) const = default;
};

enum class AnimKind { Translate, Rotate, Hide, Show };

/// One ANIM_* command. Keyframe tables map dataref value -> angle (rotate) or offset (translate).
struct AnimOp {
    AnimKind kind = AnimKind::Translate;
    DataRef dataref;
    Vec3 axis;                       ///< rotation axis (Rotate)
    std::vector<double> key_values;  ///< dataref values, ascending or descending
    std::vector<double> key_angles;  ///< degrees (Rotate)
    std::vector<Vec3> key_offsets;   ///< metres (Translate)
    double range_lo = 0, range_hi = 0; ///< Hide/Show: active when lo <= value <= hi
    std::optional<double> loop;      ///< ANIM_keyframe_loop
    int line = 0;
};

enum class ManipType {
    None,
    Noop,
    Command,
    CommandAxis,
    CommandKnob,
    CommandKnob2,
    CommandSwitchUpDown,
    CommandSwitchUpDown2,
    CommandSwitchLeftRight,
    CommandSwitchLeftRight2,
    AxisKnob,
    AxisSwitchUpDown,
    AxisSwitchLeftRight,
    Push,
    Radio,
    Toggle,
    Delta,
    Wrap,
    DragAxis,
    DragAxisPix,
    DragXY,
    DragRotate,
    Unknown,
};

std::string_view to_string(ManipType t);

struct Detent {
    double start = 0, end = 0, height = 0;
};

/// One ATTR_manip_* definition; applies to all following TRIS until the next manip/none.
struct Manipulator {
    ManipType type = ManipType::Unknown;
    std::string type_name;           ///< e.g. "command_knob" (without "ATTR_manip_")
    std::string cursor;              ///< e.g. "rotate_medium"; empty for noop
    std::vector<double> params;      ///< numeric fields in file order
    std::vector<DataRef> datarefs;   ///< dataref fields in file order
    std::vector<std::string> commands; ///< command fields in file order
    std::string tooltip;             ///< trailing free text, may be empty
    std::optional<double> wheel_delta;                 ///< ATTR_manip_wheel
    std::vector<std::pair<double, double>> keyframes;  ///< ATTR_manip_keyframe value, position
    std::vector<Detent> detents;                       ///< ATTR_axis_detent_range
    bool detented = false;                             ///< ATTR_axis_detented
    int line = 0;

    /// Interactive = something the pilot can operate (not none/noop).
    [[nodiscard]] bool interactive() const {
        return type != ManipType::None && type != ManipType::Noop;
    }
    /// Human-readable label: tooltip, else first command/dataref.
    [[nodiscard]] std::string label() const;
};

/// A TRIS command with the animation chain and manipulator state in effect at that point.
struct TriBatch {
    std::uint32_t offset = 0; ///< into Obj8::indices
    std::uint32_t count = 0;  ///< number of indices (3 per triangle)
    int chain = 0;            ///< index into Obj8::chains (0 = no animation)
    int manip = -1;           ///< index into Obj8::manips, -1 = no manipulator
    int lod = 0;              ///< 0 = first/only LOD
    bool draw_disabled = false;
    int line = 0;
};

struct Obj8 {
    std::vector<Vec3> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<AnimOp> anims;
    /// Each chain lists AnimOp indices in application order (outermost first). chains[0] is empty.
    std::vector<std::vector<int>> chains{{}};
    std::vector<Manipulator> manips;
    std::vector<TriBatch> batches;
    std::vector<std::string> warnings;
    /// Number of ATTR_manip_* lines (including none/noop/wheel/keyframe modifiers).
    int manip_lines = 0;
};

struct ParseError {
    std::string message;
    int line = 0;
};

/// Parses OBJ8 text. Returns std::nullopt on success, or the first fatal error.
/// Non-fatal oddities are appended to out.warnings.
std::optional<ParseError> parse_obj8(std::string_view text, Obj8& out);

/// Returns the current value for a dataref/command reference (e.g. live sim values).
using ValueFn = std::function<double(const DataRef&)>;

/// Value function that returns 0 for everything (rest pose).
double zero_value(const DataRef&);

/// Keyframe interpolation, clamped to the table ends.
double interpolate(const std::vector<double>& keys, const std::vector<double>& vals, double v);
Vec3 interpolate(const std::vector<double>& keys, const std::vector<Vec3>& vals, double v);

struct ChainPose {
    Mat4 transform;
    bool visible = true;
};

/// Evaluates an animation chain for the given dataref values.
ChainPose evaluate_chain(const Obj8& obj, int chain, const ValueFn& values);

/// Geometry of one manipulator, posed and transformed into the caller's frame.
struct ManipGeometry {
    int manip = -1;
    std::vector<Triangle> triangles;
    Sphere bounds;
    bool visible = false; ///< false if every batch is hidden by ANIM_hide/show
};

/// Builds posed triangles per manipulator (first LOD only). Hidden batches are skipped.
/// `object_to_frame` maps OBJ coordinates into the output frame (e.g. aircraft coordinates).
std::vector<ManipGeometry> build_manip_geometry(const Obj8& obj, const ValueFn& values,
                                                const Mat4& object_to_frame = Mat4::identity());

} // namespace vrknob
