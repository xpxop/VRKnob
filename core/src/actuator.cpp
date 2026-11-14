#include "vrknob/actuator.h"

#include <algorithm>
#include <cmath>

namespace vrknob {

std::string_view to_string(Input in) {
    switch (in) {
    case Input::Cw: return "cw";
    case Input::Ccw: return "ccw";
    case Input::PushBegin: return "push";
    case Input::PushEnd: return "release";
    }
    return "?";
}

namespace {

double param(const Manipulator& m, std::size_t i) { return i < m.params.size() ? m.params[i] : 0.0; }
const DataRef* dref(const Manipulator& m, std::size_t i) {
    return i < m.datarefs.size() && !m.datarefs[i].empty() ? &m.datarefs[i] : nullptr;
}
const std::string* cmd(const Manipulator& m, std::size_t i) {
    return i < m.commands.size() && !m.commands[i].empty() ? &m.commands[i] : nullptr;
}

Action once(const std::string& c) { return {Action::Kind::CommandOnce, c, {}, 0}; }
Action set(const DataRef& d, double v) { return {Action::Kind::SetValue, {}, d, v}; }

/// +/- step within [lo, hi] (either order).
std::vector<Action> step_clamped(const Manipulator& m, std::size_t dref_index, Input in, double step,
                                 double a, double b, const ValueFn& current) {
    const DataRef* d = dref(m, dref_index);
    if (!d || (in != Input::Cw && in != Input::Ccw) || step == 0) return {};
    const double lo = std::min(a, b), hi = std::max(a, b);
    const double v = current(*d) + (in == Input::Cw ? step : -step);
    return {set(*d, std::clamp(v, lo, hi))};
}

/// Step for continuous drags: the wheel delta, else 5 % of the range.
double drag_step(const Manipulator& m, double a, double b) {
    if (m.wheel_delta && *m.wheel_delta != 0) return std::abs(*m.wheel_delta);
    return std::abs(b - a) / 20.0;
}

} // namespace

std::vector<Action> plan_actions(const Manipulator& m, Input in, const ValueFn& current, double step,
                                 double scale) {
    const bool turn = in == Input::Cw || in == Input::Ccw;
    switch (m.type) {
    case ManipType::CommandKnob:
    case ManipType::CommandSwitchUpDown:
    case ManipType::CommandSwitchLeftRight:
    case ManipType::CommandAxis: {
        if (!turn) return {};
        const std::string* c = cmd(m, in == Input::Cw ? 0 : 1);
        return c ? std::vector<Action>{once(*c)} : std::vector<Action>{};
    }
    case ManipType::CommandKnob2:
    case ManipType::CommandSwitchUpDown2:
    case ManipType::CommandSwitchLeftRight2:
    case ManipType::Command: {
        const std::string* c = cmd(m, 0);
        if (!c) return {};
        if (in == Input::PushBegin) return {{Action::Kind::CommandBegin, *c, {}, 0}};
        if (in == Input::PushEnd) return {{Action::Kind::CommandEnd, *c, {}, 0}};
        if (m.type == ManipType::Command) return {}; // turning a plain button does nothing
        return {once(*c)};
    }
    case ManipType::AxisKnob:
    case ManipType::AxisSwitchUpDown:
    case ManipType::AxisSwitchLeftRight: {
        const double s = step > 0 ? step
                         : m.wheel_delta && *m.wheel_delta != 0 ? std::abs(*m.wheel_delta)
                                                                : std::abs(param(m, 2));
        return step_clamped(m, 0, in, s * scale, param(m, 0), param(m, 1), current);
    }
    case ManipType::DragAxis:
    case ManipType::DragAxisPix: // params: dx dy dz|dx step exp, v1 v2
        return step_clamped(m, 0, in, (step > 0 ? step : drag_step(m, param(m, 3), param(m, 4))) * scale,
                            param(m, 3), param(m, 4), current);
    case ManipType::DragRotate: // params: xyz, axis, angle1 angle2, lift, v1min v1max, v2min v2max
        return step_clamped(m, 0, in, (step > 0 ? step : drag_step(m, param(m, 9), param(m, 10))) * scale,
                            param(m, 9), param(m, 10), current);
    case ManipType::Wrap: { // params: click hold min max
        const DataRef* d = dref(m, 0);
        if (!d || !turn) return {};
        const double lo = param(m, 2), hi = param(m, 3), range = hi - lo;
        const double d_step = (step > 0 ? step : param(m, 0)) * scale;
        double v = current(*d) + (in == Input::Cw ? d_step : -d_step);
        if (range > 0) {
            if (v > hi) v -= range;
            if (v < lo) v += range;
        }
        return {set(*d, v)};
    }
    case ManipType::Delta: { // params: click hold min max
        const DataRef* d = dref(m, 0);
        if (!d || in != Input::PushBegin) return {};
        return {set(*d, std::clamp(current(*d) + param(m, 0), std::min(param(m, 2), param(m, 3)),
                                   std::max(param(m, 2), param(m, 3))))};
    }
    case ManipType::Toggle: { // params: v1 v2
        const DataRef* d = dref(m, 0);
        if (!d) return {};
        const double v1 = param(m, 0), v2 = param(m, 1);
        if (in == Input::Cw) return {set(*d, v1)};
        if (in == Input::Ccw) return {set(*d, v2)};
        if (in == Input::PushBegin) return {set(*d, current(*d) == v1 ? v2 : v1)};
        return {};
    }
    case ManipType::Push: { // params: v_down v_up
        const DataRef* d = dref(m, 0);
        if (!d) return {};
        if (in == Input::PushBegin) return {set(*d, param(m, 0))};
        if (in == Input::PushEnd) return {set(*d, param(m, 1))};
        return {};
    }
    case ManipType::Radio: {
        const DataRef* d = dref(m, 0);
        if (!d || in != Input::PushBegin) return {};
        return {set(*d, param(m, 0))};
    }
    default: return {};
    }
}

int select_part(const Control& c, Channel channel, Input in, ConcentricPrimary concentric,
                int gazed_part) {
    if (in == Input::PushBegin || in == Input::PushEnd) {
        if (channel == Channel::Primary) return c.push >= 0 ? c.push : c.primary;
        for (std::size_t i = 0; i < c.parts.size(); ++i)
            if (c.parts[i].kind == PartKind::Push && static_cast<int>(i) != c.push)
                return static_cast<int>(i);
        return -1;
    }
    int primary = c.primary, secondary = c.secondary;
    if (concentric == ConcentricPrimary::Gazed && gazed_part >= 0 &&
        static_cast<std::size_t>(gazed_part) < c.parts.size() &&
        c.parts[static_cast<std::size_t>(gazed_part)].kind == PartKind::Rotary && c.inner >= 0) {
        primary = gazed_part;
        secondary = gazed_part == c.outer ? c.inner : c.outer;
    }
    return channel == Channel::Primary ? primary : secondary;
}

InputSlot input_slot(Channel channel, Input in) {
    const bool second = channel == Channel::Secondary;
    switch (in) {
    case Input::Cw: return second ? InputSlot::Cw2 : InputSlot::Cw;
    case Input::Ccw: return second ? InputSlot::Ccw2 : InputSlot::Ccw;
    default: return second ? InputSlot::Push2 : InputSlot::Push;
    }
}

std::vector<Action> plan_input(const Control& c, const AircraftModel& model, Channel channel, Input in,
                               ConcentricPrimary concentric, int gazed_part, const ValueFn& current,
                               int* part_out, double scale) {
    scale = std::max(1.0, scale);
    if (part_out) *part_out = -1;
    const ControlConfig& cfg = c.config;
    const bool turn = in == Input::Cw || in == Input::Ccw;
    if (cfg.invert && turn) in = in == Input::Cw ? Input::Ccw : Input::Cw;
    const InputBinding& b = cfg.inputs[static_cast<std::size_t>(input_slot(channel, in))];
    const double step = channel == Channel::Primary ? cfg.step : cfg.step2;

    auto default_path = [&](Channel ch, Input input) -> std::vector<Action> {
        const int p = select_part(c, ch, input, concentric, gazed_part);
        if (p < 0) return {};
        if (part_out) *part_out = p;
        const ControlPart& part = c.parts[static_cast<std::size_t>(p)];
        const Manipulator& m = model.objects[static_cast<std::size_t>(part.object)]
                                   .obj.manips[static_cast<std::size_t>(part.manip)];
        const bool turning = input == Input::Cw || input == Input::Ccw;
        auto acts = plan_actions(m, input, current, step, turning ? scale : 1.0);
        // Command knobs: "step" = how many times the command runs per click (times acceleration).
        const auto repeat = static_cast<int>(std::lround(std::max(1.0, step) * (turning ? scale : 1.0)));
        if (repeat > 1 && acts.size() == 1 && acts[0].kind == Action::Kind::CommandOnce)
            acts = std::vector<Action>(static_cast<std::size_t>(repeat), Action(acts[0])); // copy first: no aliasing
        return acts;
    };
    auto clamp_wrap = [&](double v) {
        if (b.wrap && b.min && b.max && *b.max > *b.min) {
            const double range = *b.max - *b.min;
            while (v > *b.max) v -= range;
            while (v < *b.min) v += range;
            return v;
        }
        if (b.min) v = std::max(v, *b.min);
        if (b.max) v = std::min(v, *b.max);
        return v;
    };
    const bool press = turn || in == Input::PushBegin; // events that "do" something

    switch (b.kind) {
    case InputBinding::Kind::Default: return default_path(channel, in);
    case InputBinding::Kind::None: return {};
    case InputBinding::Kind::Command:
        if (in == Input::PushBegin) return {{Action::Kind::CommandBegin, b.command, {}, 0}};
        if (in == Input::PushEnd) return {{Action::Kind::CommandEnd, b.command, {}, 0}};
        return std::vector<Action>(static_cast<std::size_t>(std::max(1L, std::lround(std::max(1.0, step) * scale))),
                                   Action{Action::Kind::CommandOnce, b.command, {}, 0});
    case InputBinding::Kind::Add:
        if (!press) return {};
        return {set(b.dataref, clamp_wrap(current(b.dataref) + b.value * (turn ? scale : 1.0)))};
    case InputBinding::Kind::Set:
        if (!press) return {};
        return {set(b.dataref, b.value)};
    case InputBinding::Kind::Toggle:
        if (!press) return {};
        return {set(b.dataref, current(b.dataref) == b.v1 ? b.v2 : b.v1)};
    case InputBinding::Kind::Flip:
        // Use the control's own turn actions: "on" (cw) when the state is 0, else "off" (ccw).
        if (!press) return {};
        return default_path(Channel::Primary, current(b.dataref) != 0 ? Input::Ccw : Input::Cw);
    }
    return {};
}

} // namespace vrknob
