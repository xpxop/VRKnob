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
//   toggle: push flips between v1/v2; cw sets v1, ccw sets v2
//   push: push writes v_down, release writes v_up
//   detents: levers with >= 2 detent stops (ATTR_axis_detent_range, e.g. flaps) move to the next /
//       previous stop per click instead of a fixed step (PlanOptions::detents)
//   drag_xy: cw/ccw step the x dataref, cw2/ccw2 the y dataref (5 % or the wheel delta)
//   delta: push or cw adds the click delta;  radio: push or cw sets the value
//   vrconfig HOLD_MANIP on a two-command knob (spring-loaded, e.g. starter): push holds the first
//       command (begin/end) while cw/ccw still step
//   noop, none: nothing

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

struct PlanOptions {
    double step = 0;      ///< > 0 replaces the manipulator's own step for value knobs/levers
    double scale = 1.0;   ///< multiplies that step (acceleration)
    bool detents = true;  ///< levers with >= 2 detent stops move from stop to stop
    int axis = 0;         ///< drag_xy: 0 = x dataref, 1 = y dataref
};

/// Actions for one input on one manipulator. `current` reads present dataref values.
std::vector<Action> plan_actions(const Manipulator& m, Input in, const ValueFn& current,
                                 const PlanOptions& options = {});

/// Detent stops of a manipulator (sorted, unique boundaries of its ATTR_axis_detent_range).
std::vector<double> detent_stops(const Manipulator& m);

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
/// Held turns: on a two-command switch (command_switch_* without a rotate cursor) or a vrconfig
/// HOLD_MANIP part, a turn press holds its command (begin) until the input is released (end), like
/// holding a mouse click. Spring-loaded switches (Zibo 737 GPU, generators, APU start, fire tests)
/// only move while their command is held. Returns that command, or "" when the turn is handled
/// normally (knobs, profile bindings for the slot, other types). Applies invert.
std::string held_turn_command(const Control& c, const AircraftModel& model, Channel channel, Input in,
                              ConcentricPrimary concentric, int gazed_part, int* part_out = nullptr);

/// `detents` = Settings::detent_steps (the control's profile may override it).
std::vector<Action> plan_input(const Control& c, const AircraftModel& model, Channel channel, Input in,
                               ConcentricPrimary concentric, int gazed_part, const ValueFn& current,
                               int* part_out = nullptr, double scale = 1.0, bool detents = true);

} // namespace vrknob
