#include "vrknob/actuator.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>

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
    if (c.config.swap) channel = channel == Channel::Primary ? Channel::Secondary : Channel::Primary;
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
    if (cfg.swap && turn) channel = channel == Channel::Primary ? Channel::Secondary : Channel::Primary;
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

namespace {

std::string jq(const std::string& s) { // JSON string literal
    std::string o = "\"";
    for (char ch : s) {
        if (ch == '"' || ch == '\\') o += '\\';
        if (static_cast<unsigned char>(ch) < 0x20) continue;
        o += ch;
    }
    return o + "\"";
}
std::string jcmd(const std::string& c) { return "{\"command\": " + jq(c) + "}"; }
std::string jadd(const DataRef& d, double add, double a, double b, bool wrap = false) {
    return std::format("{{\"dataref\": {}, \"add\": {}, \"min\": {}, \"max\": {}{}}}", jq(d.to_string()), add,
                       std::min(a, b), std::max(a, b), wrap ? ", \"wrap\": true" : "");
}
std::string jset(const DataRef& d, double v) { return std::format("{{\"dataref\": {}, \"set\": {}}}", jq(d.to_string()), v); }

} // namespace

DefaultBinding default_binding_json(const Control& c, const AircraftModel& model, InputSlot slot) {
    const auto si = static_cast<int>(slot);
    if (si >= static_cast<int>(InputSlot::Push)) { // buttons
        const auto map = button_map(c, model);
        const ButtonAction& a = map[static_cast<std::size_t>(si - static_cast<int>(InputSlot::Push))];
        if (a.part < 0) return "\"none\"";
        if (!a.manip) return jcmd(a.command);
        const ControlPart& part = c.parts[static_cast<std::size_t>(a.part)];
        const Manipulator& m = model.objects[static_cast<std::size_t>(part.object)].obj.manips[static_cast<std::size_t>(part.manip)];
        const DataRef* d = m.datarefs.empty() || m.datarefs[0].empty() ? nullptr : &m.datarefs[0];
        if (!d) return "\"none\"";
        auto p = [&](std::size_t i) { return i < m.params.size() ? m.params[i] : 0.0; };
        if (m.type == ManipType::Toggle)
            return std::format("{{\"dataref\": {}, \"toggle\": [{}, {}]}}", jq(d->to_string()), p(0), p(1));
        if (m.type == ManipType::Radio) return jset(*d, p(0));
        if (m.type == ManipType::Delta) return jadd(*d, p(0), p(2), p(3));
        return {"\"default\"", std::format("{} = {} while pressed, {} on release", d->to_string(), p(0), p(1))};
    }
    const bool second = slot == InputSlot::Cw2 || slot == InputSlot::Ccw2;
    const Input dir = slot == InputSlot::Cw || slot == InputSlot::Cw2 ? Input::Cw : Input::Ccw;
    const Channel ch = second ? Channel::Secondary : Channel::Primary;
    int p = select_part(c, ch, dir, ConcentricPrimary::Outer, -1);
    std::size_t axis = 0;
    if (p < 0 && second && c.primary >= 0 && c.parts[static_cast<std::size_t>(c.primary)].type == ManipType::DragXY) {
        p = c.primary;
        axis = 1;
    }
    if (p < 0) return "\"none\"";
    const ControlPart& part = c.parts[static_cast<std::size_t>(p)];
    const Manipulator& m = model.objects[static_cast<std::size_t>(part.object)].obj.manips[static_cast<std::size_t>(part.manip)];
    const bool cw = dir == Input::Cw;
    const double sign = cw ? 1.0 : -1.0;
    auto prm = [&](std::size_t i) { return i < m.params.size() ? m.params[i] : 0.0; };
    const DataRef* d = axis < m.datarefs.size() && !m.datarefs[axis].empty() ? &m.datarefs[axis] : nullptr;
    switch (m.type) {
    case ManipType::CommandKnob:
    case ManipType::CommandSwitchUpDown:
    case ManipType::CommandSwitchLeftRight:
    case ManipType::CommandAxis:
        return m.commands.size() > (cw ? 0u : 1u) ? jcmd(m.commands[cw ? 0 : 1]) : "\"none\"";
    case ManipType::CommandKnob2:
    case ManipType::CommandSwitchUpDown2:
    case ManipType::CommandSwitchLeftRight2:
        return m.commands.empty() ? "\"none\"" : jcmd(m.commands[0]);
    case ManipType::AxisKnob:
    case ManipType::AxisSwitchUpDown:
    case ManipType::AxisSwitchLeftRight: {
        if (!d) return "\"none\"";
        const double st = m.wheel_delta && *m.wheel_delta != 0 ? std::abs(*m.wheel_delta) : std::abs(prm(2));
        return jadd(*d, sign * st, prm(0), prm(1));
    }
    case ManipType::DragAxis:
    case ManipType::DragAxisPix:
    case ManipType::DragRotate:
    case ManipType::DragXY: {
        if (!d) return "\"none\"";
        const std::size_t lo = m.type == ManipType::DragRotate ? 9 : m.type == ManipType::DragXY ? 2 + 2 * axis : 3;
        if (m.type != ManipType::DragXY && detent_stops(m).size() >= 2) {
            std::string stops;
            for (double v : detent_stops(m)) stops += (stops.empty() ? "" : " ") + std::format("{}", v);
            return {"\"default\"", std::format("{} moves to the next detent stop ({})", d->to_string(), stops)};
        }
        return jadd(*d, sign * drag_step(m, prm(lo), prm(lo + 1)), prm(lo), prm(lo + 1));
    }
    case ManipType::Wrap:
        return d ? jadd(*d, sign * prm(0), prm(2), prm(3), true) : "\"none\"";
    case ManipType::Toggle:
        return d ? jset(*d, cw ? prm(0) : prm(1)) : "\"none\"";
    case ManipType::Radio:
        return d && cw ? jset(*d, prm(0)) : "\"none\"";
    case ManipType::Delta:
        return d && cw ? jadd(*d, prm(0), prm(2), prm(3)) : "\"none\"";
    default: return "\"none\"";
    }
}

std::string profile_template(const Cockpit& cp, const AircraftModel& model, const std::string& aircraft) {
    // Hand-formatted (one control per block) so the file is easy to read and copy from.
    auto role = [](const Control& c, std::size_t i) {
        const int k = static_cast<int>(i);
        if (k == c.primary) return "turn";
        if (k == c.secondary) return "turn2";
        if (k == c.push) return "push";
        return "other";
    };
    std::string s = "{\n  \"_about\": " +
                    jq("VRKnob profile template for " + aircraft +
                       ". Copy entries into profiles/<aircraft>.json; to change an input, copy its line from "
                       "_defaults up as a real key (cw, ccw, cw2, ccw2, push, pull, push_left, push_right) and "
                       "edit it. Other fields: ignore, invert, step, step2, detent_steps, axis_max_rate_hz.") +
                    ",\n  \"version\": 1,\n  \"controls\": [\n";
    for (std::size_t i = 0; i < cp.controls.size(); ++i) {
        const Control& c = cp.controls[i];
        const auto& main = c.parts[static_cast<std::size_t>(c.primary >= 0 ? c.primary : 0)];
        s += "    {\n      \"label\": " + jq(c.label) + ",\n      \"match\": " + jq(main.signature) +
             ",\n      \"_object\": " + jq(main.object_file) + ",\n      \"_parts\": [";
        for (std::size_t p = 0; p < c.parts.size(); ++p)
            s += (p ? ", " : "") + jq(std::string(role(c, p)) + ": " + c.parts[p].signature);
        s += "],\n      \"_defaults\": {\n";
        for (std::size_t k = 0; k < kInputSlotNames.size(); ++k) {
            const auto d = default_binding_json(c, model, static_cast<InputSlot>(k));
            if (!d.note.empty()) s += std::format("        \"_{}_note\": {},\n", kInputSlotNames[k], jq(d.note));
            s += std::format("        \"{}\": {}{}\n", kInputSlotNames[k], d.json, k + 1 < kInputSlotNames.size() ? "," : "");
        }
        s += "      }\n    }";
        s += i + 1 < cp.controls.size() ? ",\n" : "\n";
    }
    return s + "  ]\n}\n";
}

} // namespace vrknob
