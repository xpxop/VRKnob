#include "vrknob/actuator.h"

#include <algorithm>
#include <cctype>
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

/// Lever step: to the next / previous detent stop if the manipulator has >= 2 stops (and detents
/// are on), else +/- step; clamped to [a, b].
std::vector<Action> step_lever(const Manipulator& m, std::size_t dref_index, Input in, double step, double a,
                               double b, const ValueFn& current, bool detents) {
    const DataRef* d = dref(m, dref_index);
    if (!d || (in != Input::Cw && in != Input::Ccw)) return {};
    const auto stops = detent_stops(m);
    if (!detents || stops.size() < 2) return step_clamped(m, dref_index, in, step, a, b, current);
    constexpr double kEps = 1e-4;
    const double v = current(*d);
    double target = in == Input::Cw ? stops.back() : stops.front();
    if (in == Input::Cw) {
        for (double s : stops)
            if (s > v + kEps) {
                target = s;
                break;
            }
    } else {
        for (auto it = stops.rbegin(); it != stops.rend(); ++it)
            if (*it < v - kEps) {
                target = *it;
                break;
            }
    }
    return {set(*d, std::clamp(target, std::min(a, b), std::max(a, b)))};
}

/// Step for continuous drags: the wheel delta, else 5 % of the range.
double drag_step(const Manipulator& m, double a, double b) {
    if (m.wheel_delta && *m.wheel_delta != 0) return std::abs(*m.wheel_delta);
    return std::abs(b - a) / 20.0;
}

} // namespace

std::vector<double> detent_stops(const Manipulator& m) {
    std::vector<double> s;
    for (const auto& d : m.detents) {
        s.push_back(d.start);
        s.push_back(d.end);
    }
    std::sort(s.begin(), s.end());
    s.erase(std::unique(s.begin(), s.end(), [](double a, double b) { return std::abs(a - b) < 1e-6; }), s.end());
    return s;
}

std::vector<Action> plan_actions(const Manipulator& m, Input in, const ValueFn& current, const PlanOptions& o) {
    const bool turn = in == Input::Cw || in == Input::Ccw;
    const double step = o.step, scale = o.scale;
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
        return step_lever(m, 0, in, (step > 0 ? step : drag_step(m, param(m, 3), param(m, 4))) * scale,
                          param(m, 3), param(m, 4), current, o.detents);
    case ManipType::DragRotate: // params: xyz, axis, angle1 angle2, lift, v1min v1max, v2min v2max
        return step_lever(m, 0, in, (step > 0 ? step : drag_step(m, param(m, 9), param(m, 10))) * scale,
                          param(m, 9), param(m, 10), current, o.detents);
    case ManipType::DragXY: { // params: dx dy, v1min v1max (x), v2min v2max (y); datarefs x, y
        const std::size_t a = o.axis == 1 ? 1 : 0;
        const double lo = param(m, 2 + 2 * a), hi = param(m, 3 + 2 * a);
        return step_clamped(m, a, in, (step > 0 ? step : drag_step(m, lo, hi)) * scale, lo, hi, current);
    }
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
        if (!d || (in != Input::PushBegin && in != Input::Cw)) return {};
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
        if (!d || (in != Input::PushBegin && in != Input::Cw)) return {};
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
        const auto& gs = c.parts[static_cast<std::size_t>(gazed_part)].signature;
        const bool gazed_outer = gazed_part == c.outer ||
                                 (!gs.empty() && gs == c.parts[static_cast<std::size_t>(c.outer)].signature);
        secondary = gazed_outer ? c.inner : c.outer;
    }
    return channel == Channel::Primary ? primary : secondary;
}

std::string held_turn_command(const Control& c, const AircraftModel& model, Channel channel, Input in,
                              ConcentricPrimary concentric, int gazed_part, int* part_out) {
    if (part_out) *part_out = -1;
    if (in != Input::Cw && in != Input::Ccw) return {};
    if (c.config.invert) in = in == Input::Cw ? Input::Ccw : Input::Cw;
    if (c.config.inputs[static_cast<std::size_t>(input_slot(channel, in))].kind != InputBinding::Kind::Default)
        return {}; // the profile decides
    const int p = select_part(c, channel, in, concentric, gazed_part);
    if (p < 0) return {};
    const ControlPart& part = c.parts[static_cast<std::size_t>(p)];
    const Manipulator& m =
        model.objects[static_cast<std::size_t>(part.object)].obj.manips[static_cast<std::size_t>(part.manip)];
    const bool two_commands = m.type == ManipType::CommandSwitchUpDown || m.type == ManipType::CommandSwitchLeftRight ||
                              m.type == ManipType::CommandKnob || m.type == ManipType::CommandAxis;
    const bool held = part.vr_hold || (part.kind == PartKind::Switch && (m.type == ManipType::CommandSwitchUpDown ||
                                                                         m.type == ManipType::CommandSwitchLeftRight));
    if (!two_commands || !held || m.commands.size() < 2) return {};
    if (part_out) *part_out = p;
    return m.commands[in == Input::Cw ? 0 : 1];
}

InputSlot input_slot(Channel channel, Input in) {
    const bool second = channel == Channel::Secondary;
    switch (in) {
    case Input::Cw: return second ? InputSlot::Cw2 : InputSlot::Cw;
    case Input::Ccw: return second ? InputSlot::Ccw2 : InputSlot::Ccw;
    default: return second ? InputSlot::Pull : InputSlot::Push;
    }
}

std::vector<Action> plan_input(const Control& c, const AircraftModel& model, Channel channel, Input in,
                               ConcentricPrimary concentric, int gazed_part, const ValueFn& current,
                               int* part_out, double scale, bool detents) {
    scale = std::max(1.0, scale);
    if (part_out) *part_out = -1;
    const ControlConfig& cfg = c.config;
    const bool turn = in == Input::Cw || in == Input::Ccw;
    if (cfg.invert && turn) in = in == Input::Cw ? Input::Ccw : Input::Cw;
    const InputBinding& b = cfg.inputs[static_cast<std::size_t>(input_slot(channel, in))];
    const double step = channel == Channel::Primary ? cfg.step : cfg.step2;

    auto default_path = [&](Channel ch, Input input) -> std::vector<Action> {
        int p = select_part(c, ch, input, concentric, gazed_part);
        int axis = 0;
        // drag_xy (single part): the secondary channel drives its second axis.
        if (p < 0 && ch == Channel::Secondary && c.primary >= 0 &&
            c.parts[static_cast<std::size_t>(c.primary)].type == ManipType::DragXY) {
            p = c.primary;
            axis = 1;
        }
        if (p < 0) return {};
        if (part_out) *part_out = p;
        const ControlPart& part = c.parts[static_cast<std::size_t>(p)];
        const Manipulator& m = model.objects[static_cast<std::size_t>(part.object)]
                                   .obj.manips[static_cast<std::size_t>(part.manip)];
        const bool turning = input == Input::Cw || input == Input::Ccw;
        // vrconfig HOLD_MANIP (spring-loaded two-command knob): push holds the first command.
        const bool two_commands = m.type == ManipType::CommandKnob || m.type == ManipType::CommandSwitchUpDown ||
                                  m.type == ManipType::CommandSwitchLeftRight || m.type == ManipType::CommandAxis;
        if (part.vr_hold && two_commands && !m.commands.empty() && !turning) {
            if (input == Input::PushBegin) return {{Action::Kind::CommandBegin, m.commands[0], {}, 0}};
            if (input == Input::PushEnd) return {{Action::Kind::CommandEnd, m.commands[0], {}, 0}};
        }
        PlanOptions o;
        o.step = step;
        o.scale = turning ? scale : 1.0;
        o.detents = cfg.detent_steps.value_or(detents);
        o.axis = axis;
        auto acts = plan_actions(m, input, current, o);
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

InputSlot button_slot(Button b) { return static_cast<InputSlot>(static_cast<int>(InputSlot::Push) + static_cast<int>(b)); }

namespace {

/// Button hinted by a command name (tokens split at '/' and '_'), or -1.
int button_hint(std::string_view cmd) {
    std::string token;
    int hint = -1;
    auto flush = [&] {
        std::string t;
        for (char ch : token) t += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (t == "pull") hint = static_cast<int>(Button::Pull);
        else if (t == "push" && hint < 0) hint = static_cast<int>(Button::Push);
        else if (t == "left" || t == "lft") hint = static_cast<int>(Button::Left);
        else if (t == "right" || t == "rgt") hint = static_cast<int>(Button::Right);
        else if (t == "up" && hint < 0) hint = static_cast<int>(Button::Push);
        else if ((t == "dn" || t == "down") && hint < 0) hint = static_cast<int>(Button::Pull);
        token.clear();
    };
    for (char ch : cmd) {
        if (ch == '/' || ch == '_') flush();
        else token += ch;
    }
    flush();
    return hint;
}

} // namespace

std::array<ButtonAction, 4> button_map(const Control& c, const AircraftModel& model) {
    struct Candidate {
        ButtonAction action;
        int hint = -1;
    };
    std::vector<Candidate> cand;
    // The control's push part first, then the others in order.
    std::vector<int> order;
    if (c.push >= 0) order.push_back(c.push);
    for (int i = 0; i < static_cast<int>(c.parts.size()); ++i)
        if (i != c.push) order.push_back(i);
    for (int pi : order) {
        const ControlPart& part = c.parts[static_cast<std::size_t>(pi)];
        const Manipulator& m =
            model.objects[static_cast<std::size_t>(part.object)].obj.manips[static_cast<std::size_t>(part.manip)];
        const bool two = m.commands.size() >= 2;
        // Up/down: up/down switches, and spring-loaded (HOLD_MANIP) knobs such as a starter key.
        // Left/right switches keep their left/right mapping even when spring-loaded.
        const bool lr_switch = m.type == ManipType::CommandSwitchLeftRight && part.kind != PartKind::Rotary;
        if (two && !lr_switch &&
            (m.type == ManipType::CommandSwitchUpDown ||
             (part.vr_hold && (m.type == ManipType::CommandKnob || m.type == ManipType::CommandSwitchLeftRight ||
                               m.type == ManipType::CommandAxis)))) {
            if (part.kind == PartKind::Rotary && !part.vr_hold) continue;
            cand.push_back({{pi, m.commands[0], false, m.commands[0]}, static_cast<int>(Button::Push)});
            cand.push_back({{pi, m.commands[1], false, m.commands[1]}, static_cast<int>(Button::Pull)});
        } else if (two && m.type == ManipType::CommandSwitchLeftRight && part.kind != PartKind::Rotary) {
            int h0 = button_hint(m.commands[0]), h1 = button_hint(m.commands[1]);
            const auto L = static_cast<int>(Button::Left), R = static_cast<int>(Button::Right);
            if (!((h0 == L && h1 == R) || (h0 == R && h1 == L))) h0 = h1 = -1; // unclear: fill in order
            cand.push_back({{pi, m.commands[0], false, m.commands[0]}, h0});
            cand.push_back({{pi, m.commands[1], false, m.commands[1]}, h1});
        } else if (!m.commands.empty() &&
                   (m.type == ManipType::Command || m.type == ManipType::CommandKnob2 ||
                    m.type == ManipType::CommandSwitchUpDown2 || m.type == ManipType::CommandSwitchLeftRight2)) {
            cand.push_back({{pi, m.commands[0], false, m.commands[0]}, button_hint(m.commands[0])});
        } else if (m.type == ManipType::Push || m.type == ManipType::Radio || m.type == ManipType::Delta ||
                   m.type == ManipType::Toggle) {
            const std::string what = m.datarefs.empty() ? part.label : m.datarefs[0].to_string();
            cand.push_back({{pi, {}, true, std::string(to_string(m.type)) + " " + what}, -1});
        }
    }
    std::array<ButtonAction, 4> map{};
    std::vector<char> used(cand.size(), 0);
    for (std::size_t i = 0; i < cand.size(); ++i) // 1st pass: clear hints
        if (cand[i].hint >= 0 && map[static_cast<std::size_t>(cand[i].hint)].part < 0) {
            map[static_cast<std::size_t>(cand[i].hint)] = cand[i].action;
            used[i] = 1;
        }
    for (std::size_t i = 0; i < cand.size(); ++i) { // 2nd pass: the rest in order
        if (used[i]) continue;
        for (auto& slot : map)
            if (slot.part < 0) {
                slot = cand[i].action;
                break;
            }
    }
    return map;
}

std::vector<Action> plan_button(const Control& c, const AircraftModel& model, Button b, bool press,
                                const ValueFn& current, int* part_out) {
    if (part_out) *part_out = -1;
    const InputBinding& bind = c.config.inputs[static_cast<std::size_t>(button_slot(b))];
    if (bind.kind != InputBinding::Kind::Default) {
        switch (bind.kind) {
        case InputBinding::Kind::None: return {};
        case InputBinding::Kind::Command:
            return {{press ? Action::Kind::CommandBegin : Action::Kind::CommandEnd, bind.command, {}, 0}};
        case InputBinding::Kind::Flip: // the control's own turn actions: cw if the state is 0, else ccw
            if (!press) return {};
            return plan_input(c, model, Channel::Primary, current(bind.dataref) != 0 ? Input::Ccw : Input::Cw,
                              ConcentricPrimary::Outer, -1, current, part_out);
        case InputBinding::Kind::Add:
        case InputBinding::Kind::Set:
        case InputBinding::Kind::Toggle: {
            if (!press) return {};
            double v = bind.value;
            if (bind.kind == InputBinding::Kind::Add) {
                v = current(bind.dataref) + bind.value;
                if (bind.wrap && bind.min && bind.max && *bind.max > *bind.min) {
                    const double range = *bind.max - *bind.min;
                    while (v > *bind.max) v -= range;
                    while (v < *bind.min) v += range;
                } else {
                    if (bind.min) v = std::max(v, *bind.min);
                    if (bind.max) v = std::min(v, *bind.max);
                }
            } else if (bind.kind == InputBinding::Kind::Toggle) {
                v = current(bind.dataref) == bind.v1 ? bind.v2 : bind.v1;
            }
            return {set(bind.dataref, v)};
        }
        default: break;
        }
    }
    const auto map = button_map(c, model);
    const ButtonAction& a = map[static_cast<std::size_t>(b)];
    if (a.part < 0) return {};
    if (part_out) *part_out = a.part;
    if (a.manip) {
        const ControlPart& part = c.parts[static_cast<std::size_t>(a.part)];
        const Manipulator& m =
            model.objects[static_cast<std::size_t>(part.object)].obj.manips[static_cast<std::size_t>(part.manip)];
        return plan_actions(m, press ? Input::PushBegin : Input::PushEnd, current);
    }
    return {{press ? Action::Kind::CommandBegin : Action::Kind::CommandEnd, a.command, {}, 0}};
}

} // namespace vrknob
