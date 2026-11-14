#pragma once
// The interactive cockpit as VRKnob sees it: manipulators grouped into physical controls, plus
// two ray-cast structures in the OBJ frame (+x right, +y up, -z forward, metres):
//   - hotspots: the posed triangles of every manipulator (including ATTR_draw_disable ones),
//   - scene:    visible, non-moving cockpit geometry near the pilot (for gaze hits/occlusion).

#include "vrknob/aircraft.h"
#include "vrknob/profile.h"
#include "vrknob/raycast.h"
#include "vrknob/settings.h"

#include <string>
#include <vector>

namespace vrknob {

enum class PartKind {
    Rotary, ///< knobs: command_knob(2), axis_knob, drag_rotate, wrap
    Push,   ///< buttons: command, push, radio, toggle
    Switch, ///< command_switch_*, axis_switch_*
    Other,  ///< levers and drags: drag_axis, drag_xy, command_axis, delta, ...
};

PartKind part_kind(ManipType t);

/// One manipulator that belongs to a control.
struct ControlPart {
    int object = -1; ///< index into AircraftModel::objects
    int manip = -1;  ///< index into Obj8::manips
    ManipType type = ManipType::Unknown;
    PartKind kind = PartKind::Other;
    Sphere bounds;   ///< OBJ frame
    std::string label;
    std::string signature; ///< manip_signature(), used by profiles
    std::string object_file; ///< _obja file name of the object it belongs to
};

/// A physical control: one or more co-located manipulators (e.g. concentric knobs, knob + push).
struct Control {
    std::string label;
    std::vector<ControlPart> parts;
    Sphere bounds;     ///< encloses all parts
    int outer = -1;    ///< largest rotary part (part index), -1 if none
    int inner = -1;    ///< second rotary part of a concentric pair, -1 if none
    int primary = -1;  ///< part driven by vrknob/cw, ccw (after applying ConcentricPrimary)
    int secondary = -1;///< part driven by vrknob/cw2, ccw2, -1 if none
    int push = -1;     ///< part driven by vrknob/push, -1 if none
    ControlConfig config; ///< from the aircraft profile (defaults otherwise)
};

/// Merges parts into controls when
///  - their centres coincide (closer than half the smaller radius), or
///  - the smaller part's centre lies inside a larger rotary part and it is either an inner knob
///    (30-80 % of the outer radius) or a push button (knob with push function).
/// Same-size neighbours (switch rows) and buttons on large non-rotary hotspots stay separate.
std::vector<Control> group_parts(std::vector<ControlPart> parts);

/// Fills outer/inner/primary/secondary/push and the label from the parts.
void assign_roles(Control& c, ConcentricPrimary concentric);

/// Hotspot triangle payload: control index and part index.
constexpr std::uint32_t encode_hotspot(std::size_t control, std::size_t part) {
    return static_cast<std::uint32_t>(control << 8 | (part & 0xff));
}
constexpr std::size_t hotspot_control(std::uint32_t id) { return id >> 8; }
constexpr std::size_t hotspot_part(std::uint32_t id) { return id & 0xff; }

struct Cockpit {
    std::vector<Control> controls;
    TriangleBvh hotspots; ///< payload: encode_hotspot(control, part)
    TriangleBvh scene;    ///< payload: object index
    Vec3 cg_offset;       ///< OBJ = aircraft (CG) frame + cg_offset
    Vec3 pilot_eye;       ///< OBJ frame (acf _pe_xyz)
    std::vector<std::string> warnings;
    /// Profile summary: entries read, controls selected, controls ignored.
    int profile_entries = 0, profile_matched = 0, profile_ignored = 0;
};

/// Hotspot triangles of each control (index = control index), e.g. for highlight shells.
std::vector<std::vector<Triangle>> control_triangles(const Cockpit& cockpit);

/// Every dataref (not command) that build_cockpit may read through its ValueFn: object hide
/// datarefs and all ANIM datarefs. Lets the plugin sample them on the main thread and build the
/// cockpit on a worker thread. Duplicates removed.
std::vector<DataRef> referenced_datarefs(const AircraftModel& model);

/// Builds the cockpit. `values` supplies dataref values for hide/show (object-level
/// _obj_hide_dataref and ANIM_hide/show) and for posing manipulators; zero_value gives the rest
/// pose. Must not touch XPLM itself: the plugin passes a ValueFn that reads cached values.
/// Ignored controls (profile "ignore") stay in `controls` (so templates list them) but get no
/// hotspot triangles and are skipped by the resolver.
Cockpit build_cockpit(const AircraftModel& model, const ValueFn& values, const Settings& settings,
                      const Profile* profile = nullptr);

/// True if profile entry `e` selects control `c`.
bool entry_selects(const ProfileEntry& e, const Control& c);

/// A profile listing every control with its label, match signature and notes ("_" keys); valid
/// as a profile as-is (it changes nothing). Users copy entries into their own profile.
std::string profile_template(const Cockpit& cockpit, const std::string& aircraft);

} // namespace vrknob
