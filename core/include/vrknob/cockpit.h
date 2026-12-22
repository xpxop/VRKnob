// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// The interactive cockpit as VRKnob sees it: manipulators grouped into physical controls, plus
// two ray-cast structures in the OBJ frame (+x right, +y up, -z forward, metres):
//   - hotspots: the posed triangles of every manipulator (including ATTR_draw_disable ones),
//   - scene:    visible, non-moving cockpit geometry near the pilot (for gaze hits/occlusion).

#include "vrknob/aircraft.h"
#include "vrknob/groups.h"
#include "vrknob/obj_writer.h"
#include "vrknob/profile.h"
#include "vrknob/raycast.h"
#include "vrknob/settings.h"

#include <map>
#include <optional>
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
/// Like part_kind(t), but a non-button manipulator with a "rotate_*" cursor is a knob (Rotary):
/// e.g. the Zibo 737 builds its radio knobs as command_switch_left_right + rotate_medium/large.
PartKind part_kind(ManipType t, std::string_view cursor);

/// The triangles of one TRIS batch of a manipulator, in raw OBJ coordinates (before its animation
/// chain and the attachment transform).
struct PartBatch {
    int chain = 0; ///< index into Obj8::chains
    std::vector<Triangle> raw;
};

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

    Mat4 object_xf;                ///< attachment transform of its object
    std::vector<PartBatch> batches; ///< raw geometry per animation chain
    /// Indices into Cockpit::dynamic_refs of every dataref/command that moves, hides or shows this
    /// part (its chains and its object's hide dataref). Empty = static part.
    std::vector<int> refs;
    bool visible = true;           ///< current visibility
    std::vector<Triangle> posed;   ///< current pose of the visible batches, OBJ frame
    bool vr_hold = false;          ///< vrconfig HOLD_MANIP: spring-loaded, push holds the first command
    int rotate_size = 0;           ///< cursor rotate_small/medium/large = 1/2/3 (outer knob hint), 0 = other
    [[nodiscard]] bool dynamic() const { return !refs.empty(); }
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
    bool visible = true;  ///< any part visible
    /// Added control (profile "add"): one part without manipulator (object = manip = -1), a sphere
    /// of hotspot triangles; does nothing unless its inputs are bound.
    std::optional<AddedControl> added;
};

/// The manipulator of a part; an empty one (no type, commands or datarefs) for added controls.
const Manipulator& part_manip(const AircraftModel& model, const ControlPart& part);

/// Merges parts into controls when
///  - their centres coincide (closer than half the smaller radius), or
///  - two knobs overlap (centres closer than 1.25 x the larger radius, smaller >= 30 % of it):
///    a concentric knob, or
///  - a push button's centre lies inside a knob (knob with push function).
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
    bool gaze_only_selected = false; ///< from the profile; see responds()
    TriangleBvh hotspots; ///< static parts only; payload: encode_hotspot(control, part)
    /// Moving / hideable parts (M2c): re-posed by update_dynamic(), hit-tested from these lists.
    std::vector<DataRef> dynamic_refs;
    std::vector<double> dynamic_values;               ///< values of the current pose
    std::vector<std::pair<int, int>> dynamic_parts;   ///< (control, part)
    std::vector<Triangle> dynamic_tris;               ///< visible posed triangles of dynamic parts
    std::vector<std::uint32_t> dynamic_ids;           ///< payload per triangle (encode_hotspot)
    TriangleBvh scene;    ///< payload: object index
    /// Static scene geometry that can be hidden (object hide dataref, hide/show in a non-moving
    /// chain), with its visibility at build time. The scene is not re-posed at runtime: the plugin
    /// checks scene_visibility_changes() every few seconds and rebuilds the cockpit when enough
    /// nearby geometry appeared or disappeared (aircraft plugins that create or set these datarefs
    /// after the aircraft loaded, aircraft options switched in flight).
    struct SceneChain {
        int object = 0, chain = 0;
        bool visible = true;
        int tris = 0; ///< triangles near the pilot
    };
    std::vector<SceneChain> scene_chains;
    std::vector<DataRef> scene_refs; ///< the datarefs scene_chains depend on (to sample)
    /// Profile "static_datarefs": their geometry is in the scene, posed at the build value; a rebuild
    /// follows when one changes (scene_visibility_changes counts their nearby triangles).
    std::vector<DataRef> static_refs;
    std::vector<double> static_ref_values;
    std::vector<int> static_ref_tris;
    /// Nearby triangles left out of the scene because a dataref moves them (by dataref; for obj8dump:
    /// candidates for "static_datarefs").
    std::map<std::string, int> moving_tris;
    /// Dataref values fixed by the profile ("dataref_values"); they replace the sim's values.
    std::map<std::string, double> value_overrides;
    std::vector<std::pair<std::size_t, double>> dynamic_overrides; ///< (index in dynamic_refs, value)
    Vec3 cg_offset;       ///< OBJ = aircraft (CG) frame + cg_offset
    Vec3 pilot_eye;       ///< OBJ frame (acf _pe_xyz)
    std::vector<std::string> warnings;
    /// Profile summary: entries read, controls selected, controls ignored.
    int profile_entries = 0, profile_matched = 0, profile_ignored = 0;
    /// Control list groups (groups.h): automatic ones, and the shown ones after renames / overrides.
    std::vector<ControlGroup> auto_groups;
    std::vector<int> auto_group;                    ///< per control: index into auto_groups
    std::vector<ControlGroup> groups;
    std::vector<int> control_group;                 ///< per control: index into groups
    std::map<std::string, std::string> group_names; ///< renames in effect (from the profile)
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

/// Number of scene triangles (near the pilot) whose visibility differs between `values` and the
/// build. Main-thread cheap: only hide/show evaluation of the recorded scene chains.
int scene_visibility_changes(const Cockpit& cockpit, const AircraftModel& model, const ValueFn& values);

/// Re-poses the dynamic parts for new dataref values (aligned with `cockpit.dynamic_refs`; command
/// references carry their pressed state 0/1). Only parts whose inputs changed are recomputed.
/// Returns true if anything changed.
bool update_dynamic(Cockpit& cockpit, const AircraftModel& model, const std::vector<double>& values);

/// Highlight geometry of a control: per part and batch, the inflated raw triangles wrapped in a
/// copy of the part's animation chain (plus its object's attachment transform and hide dataref),
/// so X-Plane animates the highlight exactly like the original.
std::vector<AnimatedGroup> highlight_groups(const Cockpit& cockpit, const AircraftModel& model,
                                           std::size_t control, double factor, double extra);

/// True if profile entry `e` selects control `c`.
bool entry_selects(const ProfileEntry& e, const Control& c);

/// (profile_template() lives in actuator.h: it needs the default input mapping.)

} // namespace vrknob
