#pragma once
// Maps encoder/button input onto what a manipulator would do when operated with the mouse.
// Pure planning: returns the commands to run / dataref values to write; the plugin executes them.
//
// Mapping (MVP, detents ignored):
//   two-command types (command_knob, command_switch_*, command_axis): cw -> first command,
//       ccw -> second command (the order the OBJ lists them; aircraft differ, M2 profiles can flip)
//   one-command types (command, command_*2): push -> begin/end (held), cw/ccw -> once
//       only for command_knob2 / command_switch_*2 (pure buttons ignore turning)
//   axis_knob, axis_switch_*: +/- click delta (or the wheel delta), clamped
//   drag_axis, drag_axis_pix, drag_rotate: +/- wheel delta, else 5 % of the range, clamped
//   wrap: +/- click delta, wrapping within [min, max]
//   delta: push adds the click delta, clamped
//   toggle: push flips between v1/v2; cw sets v1, ccw sets v2
//   push: push writes v_down, release writes v_up;  radio: push writes v_down
//   drag_xy, noop, none: nothing

#include "vrknob/cockpit.h"
#include "vrknob/aircraft.h"
#include "vrknob/obj8.h"
#include "vrknob/profile.h"

#include <string>
#include <vector>

namespace vrknob {

enum class Input { Cw, Ccw, PushBegin, PushEnd };
std::string_view to_string(Input in);

struct Action {
    enum class Kind { CommandOnce, CommandBegin, CommandEnd, SetValue };
    Kind kind = Kind::CommandOnce;
    std::string command; ///< command kinds
    DataRef dataref;     ///< SetValue
    double value = 0;    ///< SetValue
    bool operator==(const Action&) const = default;
};

/// Actions for one input on one manipulator. `current` reads present dataref values.
/// `step` > 0 replaces the manipulator's own step for value knobs/levers (axis, drag, wrap).
/// `scale` multiplies the step (default or override) of value knobs/levers.
std::vector<Action> plan_actions(const Manipulator& m, Input in, const ValueFn& current, double step = 0,
                                 double scale = 1.0);

/// Which input channel a command belongs to: 1 = vrknob/cw|ccw|push, 2 = vrknob/cw2|ccw2|push2.
enum class Channel { Primary, Secondary };

/// The part of `c` that receives `in` on `channel` (-1 = none).
///  - turning: primary/secondary rotary part. With ConcentricPrimary::Gazed the knob the gaze
///    hit at lock time (`gazed_part`, if rotary) is primary and the other rotary is secondary.
///  - push: the control's push part; if it has none, the primary part (e.g. a toggle switch).
///    Push on the secondary channel uses a second push part if there is one.
int select_part(const Control& c, Channel channel, Input in, ConcentricPrimary concentric,
                int gazed_part);

/// The profile input slot for an input on a channel (release maps to the push slot).
InputSlot input_slot(Channel channel, Input in);

/// Full input handling for a control, applying its profile config (control.config):
/// invert -> binding override for the slot -> default (select_part + plan_actions with the
/// configured step; command knobs repeat their command `step` times).
/// `part_out` receives the part used by the default path (-1 for bindings).
/// `scale` (>= 1, from encoder acceleration) multiplies value steps and command repeats of turns.
std::vector<Action> plan_input(const Control& c, const AircraftModel& model, Channel channel, Input in,
                               ConcentricPrimary concentric, int gazed_part, const ValueFn& current,
                               int* part_out = nullptr, double scale = 1.0);

} // namespace vrknob
