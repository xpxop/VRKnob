// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/control_editor.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace vrknob {

namespace {

constexpr int kOptionBase = 100, kEncoderBase = 200, kTargetBase = 300;

// Layout (window coordinates, y down).
constexpr int kTabTop = 6, kTabBottom = 34, kHeaderTop = 38, kRowsTop = 64, kRowH = 26, kMaxRows = 9;
constexpr int kMargin = 10, kLessL = 476, kLessR = 508, kMoreL = 512, kMoreR = 544, kResetL = 550,
              kResetR = kEditorWidth - kMargin;
constexpr int kInputLabelR = 90, kOptionLabelR = 250;
constexpr int kActionsTop = kRowsTop + kMaxRows * kRowH + 6, kHelpTop = kActionsTop + 30;

/// Nice step values for "step" / "step2" (dataref delta, or repeats for command knobs).
constexpr double kStepLadder[] = {0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 3, 4, 5, 10, 20, 50, 100};

struct OptionalField {
    const char* key;   ///< profile key = settings key
    const char* label;
    std::optional<double> ControlConfig::* field;
};
constexpr OptionalField kEncoderFields[] = {
    {"bounce_max_s", "Bounce max (s)", &ControlConfig::bounce_max_s},
    {"bounce_ratio", "Bounce ratio", &ControlConfig::bounce_ratio},
    {"reverse_window_s", "Reverse window (s)", &ControlConfig::reverse_window_s},
    {"accel_cutoff1_hz", "Accel cutoff 1 (Hz)", &ControlConfig::accel_cutoff1_hz},
    {"accel_cutoff2_hz", "Accel cutoff 2 (Hz)", &ControlConfig::accel_cutoff2_hz},
    {"accel_rate1_hz", "Accel rate 1 (steps/s)", &ControlConfig::accel_rate1_hz},
    {"accel_rate2_hz", "Accel rate 2 (steps/s)", &ControlConfig::accel_rate2_hz},
    {"hold_fast_s", "Hold delay (s)", &ControlConfig::hold_fast_s},
    {"hold_rate_hz", "Hold rate (steps/s)", &ControlConfig::hold_rate_hz},
};

const SettingRow* setting_row(std::string_view key) {
    for (const auto& r : setting_rows())
        if (r.key == key) return &r;
    return nullptr;
}

std::string num(double v) { return std::format("{:g}", v); }

/// Keeps the end of long texts (command names differ at the end).
std::string fit(const std::string& s, std::size_t max) {
    return s.size() <= max ? s : "..." + s.substr(s.size() - (max - 3));
}

void add_choice(std::vector<InputBinding>& list, const InputBinding& b) {
    for (const auto& x : list)
        if (same_binding(x, b)) return;
    list.push_back(b);
}

int choice_index(const std::vector<InputBinding>& list, const InputBinding& b) {
    for (std::size_t i = 0; i < list.size(); ++i)
        if (same_binding(list[i], b)) return static_cast<int>(i);
    return -1;
}

double ladder_step(double v, int dir) {
    if (v <= 0) return dir > 0 ? 1.0 : 0.0; // unset: + starts at 1, - stays unset
    const auto n = std::size(kStepLadder);
    if (dir > 0) {
        for (double x : kStepLadder)
            if (x > v * (1 + 1e-9)) return x;
        return kStepLadder[n - 1];
    }
    for (std::size_t i = n; i-- > 0;)
        if (kStepLadder[i] < v * (1 - 1e-9)) return kStepLadder[i];
    return 0.0; // below the smallest: back to the model's step
}

struct OptionRow {
    int id;
    const char* label;
    const char* help;
};
constexpr OptionRow kOptions[] = {
    {kOptionBase + 0, "Ignore", "Off for the gaze and the hands (e.g. a large hotspot that steals the gaze)."},
    {kOptionBase + 1, "Invert", "Swap the turn directions (cw <-> ccw, cw2 <-> ccw2)."},
    {kOptionBase + 2, "Swap channels", "cw/ccw act as cw2/ccw2 and vice versa (e.g. heading on cw)."},
    {kOptionBase + 3, "Step (cw/ccw)", "Per click: dataref amount for value knobs, repeats for command knobs."},
    {kOptionBase + 4, "Step (cw2/ccw2)", "Like Step, for the secondary channel."},
    {kOptionBase + 5, "Detent steps", "Levers with detents move stop to stop (global setting otherwise)."},
    {kOptionBase + 6, "Axis max steps/s", "Joystick axis speed at full deflection for this control."},
    {kOptionBase + 7, "Group", "Group in the control list (Edit all controls > Groups); default = automatic."},
};

std::string option_value(const ControlEditor& e, const Settings& g, int id) {
    const ControlConfig& c = e.config;
    switch (id - kOptionBase) {
    case 0: return c.ignore ? "on" : "off";
    case 1: return c.invert ? "on" : "off";
    case 2: return c.swap ? "on" : "off";
    case 3: return c.step > 0 ? num(c.step) : "model";
    case 4: return c.step2 > 0 ? num(c.step2) : "model";
    case 5: return c.detent_steps ? (*c.detent_steps ? "on" : "off")
                                  : std::string("global (") + (g.detent_steps ? "on" : "off") + ")";
    case 7: {
        if (!c.group) return "auto: " + fit(e.auto_group_title, 30);
        for (std::size_t i = 1; i < e.group_values.size(); ++i)
            if (e.group_values[i] == *c.group) return fit(e.group_titles[i], 36);
        return fit(*c.group, 36);
    }
    case 6: return c.axis_max_rate_hz ? num(*c.axis_max_rate_hz)
                                      : "global (" + num(g.axis_turn.max_rate_hz) + ")";
    default: return {};
    }
}

constexpr OptionRow kTargetRows[] = {
    {kTargetBase + 0, "Gaze", "Responds to the gaze (head or eyes). Off: the gaze goes through it."},
    {kTargetBase + 1, "Hands", "Responds to the VR controllers. Off: they point through it."},
    {kTargetBase + 2, "Gaze size", "Larger response area for the gaze (x control size); the dashed ring shows it."},
    {kTargetBase + 3, "Hand size", "Larger response area for the controllers; the dashed ring shows it."},
};

std::string target_value(const ControlEditor& e, int row) {
    const ControlConfig& c = e.config;
    switch (row) {
    case 0: return responds(c, e.gaze_only_selected, TargetedBy::Gaze) ? "on" : "off";
    case 1: return responds(c, e.gaze_only_selected, TargetedBy::Hands) ? "on" : "off";
    case 2: return num(c.gaze_size) + " x";
    default: return num(c.hand_size) + " x";
    }
}
bool target_changed(const ControlConfig& c, int row) {
    return row == 0   ? c.ignore || c.gaze.has_value()
           : row == 1 ? c.ignore || c.hands.has_value()
           : row == 2 ? c.gaze_size > 1
                      : c.hand_size > 1;
}

bool option_is_bool(int id) { return id <= kOptionBase + 2; }

} // namespace

std::string binding_short(const InputBinding& b) {
    switch (b.kind) {
    case InputBinding::Kind::Default: return "default";
    case InputBinding::Kind::None: return "nothing";
    case InputBinding::Kind::Command: return b.command;
    case InputBinding::Kind::Flip: return "flip by " + b.dataref.to_string();
    case InputBinding::Kind::Set: return b.dataref.to_string() + " = " + num(b.value);
    case InputBinding::Kind::Toggle: return b.dataref.to_string() + " " + num(b.v1) + " <-> " + num(b.v2);
    case InputBinding::Kind::Add: {
        std::string s = b.dataref.to_string() + (b.value >= 0 ? " +" : " ") + num(b.value);
        if (b.min && b.max) s += " [" + num(*b.min) + ".." + num(*b.max) + "]";
        if (b.wrap) s += " wrap";
        return s;
    }
    }
    return {};
}

ControlEditor open_editor(const Cockpit& cockpit, const AircraftModel& model, int control) {
    ControlEditor e;
    if (control < 0 || static_cast<std::size_t>(control) >= cockpit.controls.size()) return e;
    const Control& c = cockpit.controls[static_cast<std::size_t>(control)];
    e.control = control;
    e.title = c.label;
    const ProfileEntry key = control_entry(cockpit, control); // same key as the template
    e.label = key.label;
    e.match = key.match;
    e.config = key.config;
    e.original = e.config;
    e.add = c.added;
    e.gaze_only_selected = cockpit.gaze_only_selected;

    // Everything the model offers for this control.
    std::vector<InputBinding> offered;
    std::array<InputBinding, 8> defaults{};
    for (std::size_t k = 0; k < 8; ++k) {
        const auto d = default_binding_json(c, model, static_cast<InputSlot>(k));
        InputBinding b;
        std::string err;
        if (parse_binding_text(d.json, b, err)) defaults[k] = b;
        if (b.kind == InputBinding::Kind::Default) e.model_text[k] = d.note.empty() ? "model behaviour" : d.note;
        else e.model_text[k] = binding_short(b);
        if (b.kind != InputBinding::Kind::Default && b.kind != InputBinding::Kind::None) add_choice(offered, b);
    }
    for (const auto& p : c.parts) {
        const Manipulator& m =
            part_manip(model, p);
        for (const auto& cmd : m.commands) {
            if (cmd.empty()) continue;
            InputBinding b;
            b.kind = InputBinding::Kind::Command;
            b.command = cmd;
            add_choice(offered, b);
        }
    }
    for (std::size_t k = 0; k < 8; ++k) {
        auto& list = e.choices[k];
        list.push_back(InputBinding{}); // default
        InputBinding none;
        none.kind = InputBinding::Kind::None;
        list.push_back(none);
        // This input's own default action first, then the rest.
        if (defaults[k].kind != InputBinding::Kind::Default && defaults[k].kind != InputBinding::Kind::None)
            add_choice(list, defaults[k]);
        for (const auto& b : offered) add_choice(list, b);
        add_choice(list, e.config.inputs[k]); // e.g. a typed command from the profile
    }
    // Groups.
    e.group_values.push_back({});
    e.group_titles.push_back("automatic");
    for (const auto& g : cockpit.groups) {
        e.group_values.push_back(group_key(g));
        e.group_titles.push_back(g.title());
    }
    if (static_cast<std::size_t>(control) < cockpit.auto_group.size()) {
        const int ag = cockpit.auto_group[static_cast<std::size_t>(control)];
        if (ag >= 0) {
            const std::string auto_title = cockpit.auto_groups[static_cast<std::size_t>(ag)].auto_title;
            e.auto_group_title = auto_title;
            for (const auto& g : cockpit.groups)
                if (g.auto_title == auto_title) e.auto_group_title = g.title(); // renamed
        }
    }
    return e;
}

ProfileEntry control_entry(const Cockpit& cockpit, int control) {
    ProfileEntry p;
    if (control < 0 || static_cast<std::size_t>(control) >= cockpit.controls.size()) return p;
    const Control& c = cockpit.controls[static_cast<std::size_t>(control)];
    p.label = c.label;
    p.match = c.parts[static_cast<std::size_t>(c.primary >= 0 ? c.primary : 0)].signature;
    p.config = c.config;
    p.config.from_profile = false;
    p.add = c.added;
    return p;
}

ProfileEntry editor_entry(const ControlEditor& e) {
    ProfileEntry p;
    p.label = e.label;
    p.match = e.match;
    p.object = e.object;
    p.config = e.config;
    p.add = e.add;
    return p;
}

void set_slot_command(ControlEditor& e, int slot, const std::string& command) {
    if (slot < 0 || slot >= 8 || command.empty()) return;
    InputBinding b;
    b.kind = InputBinding::Kind::Command;
    b.command = command;
    add_choice(e.choices[static_cast<std::size_t>(slot)], b);
    e.config.inputs[static_cast<std::size_t>(slot)] = b;
}

const std::vector<std::string>& editor_pages() {
    static const std::vector<std::string> p{"Inputs", "Options", "Encoder", "Targeting"};
    return p;
}

int editor_window_height() { return kHelpTop + 28; }

std::vector<UiItem> editor_page(const ControlEditor& e, const Settings& g, int hover_row) {
    std::vector<UiItem> items;
    const auto& pages = editor_pages();
    const int page = std::clamp(e.page, 0, static_cast<int>(pages.size()) - 1);
    const int tab_w = (kEditorWidth - 2 * kMargin) / static_cast<int>(pages.size());
    for (std::size_t i = 0; i < pages.size(); ++i) {
        UiItem t;
        t.kind = UiItem::Kind::Tab;
        const int l = kMargin + static_cast<int>(i) * tab_w;
        t.rect = {l + 2, kTabTop, l + tab_w - 2, kTabBottom};
        t.text = pages[i];
        t.group = static_cast<int>(i);
        t.active = static_cast<int>(i) == page;
        items.push_back(std::move(t));
    }
    const bool in_file = !config_is_default(e.config);
    if (e.add) { // added control: rename button in the header
        items.push_back({UiItem::Kind::Label,
                         {kMargin, kHeaderTop, kEditorWidth - kMargin - 104, kHeaderTop + 22},
                         fit(e.title, 40) + "   (added control)"});
        UiItem rn{UiItem::Kind::Run, {kEditorWidth - kMargin - 100, kHeaderTop, kEditorWidth - kMargin, kHeaderTop + 22},
                  "rename"};
        rn.group = static_cast<int>(EditorAction::Rename);
        items.push_back(std::move(rn));
    } else {
        items.push_back({UiItem::Kind::Label,
                         {kMargin, kHeaderTop, kEditorWidth - kMargin, kHeaderTop + 22},
                         fit(e.title, 48) + (in_file ? "   (profile entry, saved automatically)" : "   (model defaults)")});
    }
    std::string help = "Look at a control and press vrknob/edit (or use the menu) to edit another one.";
    int y = kRowsTop;
    auto row = [&](int id, const std::string& label, int label_r, const std::string& value, bool changed,
                   bool cycle, const char* row_help) {
        const int b = y + kRowH - 3;
        if (id == hover_row) help = row_help;
        items.push_back({UiItem::Kind::Label, {kMargin, y, label_r - 4, b}, label, id});
        UiItem v{UiItem::Kind::Value, {label_r, y, kLessL - 6, b}, value, id};
        v.active = changed;
        items.push_back(std::move(v));
        items.push_back({UiItem::Kind::Minus, {kLessL, y, kLessR, b}, cycle ? "<" : "-", id});
        items.push_back({UiItem::Kind::Plus, {kMoreL, y, kMoreR, b}, cycle ? ">" : "+", id});
        items.push_back({UiItem::Kind::Reset, {kResetL, y, kResetR, b}, "default", id});
        y += kRowH;
    };
    if (page == 0) {
        static const char* helps[8] = {
            "cw: turn right (encoder / axis). < > picks an action; type command sets this input.",
            "ccw: turn left.", "cw2: secondary (inner) knob right.", "ccw2: secondary (inner) knob left.",
            "push (btn 1): held like a mouse click.", "pull (btn 2).", "push_left (btn 3).",
            "push_right (btn 4)."};
        for (int k = 0; k < 8; ++k) {
            const auto& b = e.config.inputs[static_cast<std::size_t>(k)];
            const std::string value = b.kind == InputBinding::Kind::Default
                                          ? "default: " + e.model_text[static_cast<std::size_t>(k)]
                                          : binding_short(b);
            row(k, std::string(k == e.slot ? "> " : "  ") + std::string(kInputSlotNames[static_cast<std::size_t>(k)]),
                kInputLabelR, fit(value, 54), b.kind != InputBinding::Kind::Default, true, helps[k]);
        }
    } else if (page == 1) {
        for (const auto& o : kOptions) {
            const std::string v = option_value(e, g, o.id);
            const bool changed = v != option_value(ControlEditor{}, g, o.id);
            row(o.id, o.label, kOptionLabelR, v, o.id == kOptionBase + 7 ? e.config.group.has_value() : changed,
                (o.id >= kOptionBase + 5 && o.id != kOptionBase + 6) || option_is_bool(o.id), o.help);
        }
    } else if (page == kTargetingPage) {
        for (const auto& o : kTargetRows)
            row(o.id, o.label, kOptionLabelR, target_value(e, o.id - kTargetBase),
                target_changed(e.config, o.id - kTargetBase), o.id < kTargetBase + 2, o.help);
    } else {
        for (std::size_t i = 0; i < std::size(kEncoderFields); ++i) {
            const auto& f = kEncoderFields[i];
            const auto& v = e.config.*(f.field);
            const SettingRow* sr = setting_row(f.key);
            const std::string text = v ? num(*v) : "global (" + (sr ? row_value_text(g, *sr) : std::string("?")) + ")";
            row(kEncoderBase + static_cast<int>(i), f.label, kOptionLabelR, text, v.has_value(), false,
                sr ? sr->help.c_str() : "");
        }
    }
    // Action buttons.
    const int ab = kActionsTop + 24, w = (kEditorWidth - 2 * kMargin) / 4;
    auto action = [&](int slot, EditorAction a, const char* text) {
        UiItem it{UiItem::Kind::Run, {kMargin + slot * w + 2, kActionsTop, kMargin + (slot + 1) * w - 2, ab}, text};
        it.group = static_cast<int>(a);
        items.push_back(std::move(it));
    };
    if (page == 0) action(0, EditorAction::Type, "type command");
    action(1, EditorAction::Undo, "undo changes");
    action(2, EditorAction::Remove, e.add ? "delete control" : "remove entry");
    action(3, EditorAction::Close, "close");
    items.push_back({UiItem::Kind::Help, {kMargin, kHelpTop, kEditorWidth - kMargin, kHelpTop + 22}, help});
    return items;
}

EditorClick click_editor(ControlEditor& e, const Settings& g, const UiItem& item) {
    EditorClick res;
    const bool ignore_before = e.config.ignore;
    if (item.kind == UiItem::Kind::Tab) {
        e.page = item.group;
        return res;
    }
    if (item.kind == UiItem::Kind::Run) {
        switch (static_cast<EditorAction>(item.group)) {
        case EditorAction::Type: res.action = EditorAction::Type; return res;
        case EditorAction::Close: res.action = EditorAction::Close; return res;
        case EditorAction::Rename:
            if (e.add) res.action = EditorAction::Rename;
            return res;
        case EditorAction::Remove:
            if (e.add) { // the plugin deletes the control (profile entry + rebuild)
                res.action = EditorAction::Remove;
                return res;
            }
            e.config = ControlConfig{};
            break;
        case EditorAction::Undo: e.config = e.original; break;
        default: return res;
        }
        res.changed = true;
        res.rebuild = e.config.ignore != ignore_before;
        return res;
    }
    const int dir = item.kind == UiItem::Kind::Plus ? 1 : item.kind == UiItem::Kind::Minus ? -1 : 0;
    const bool reset = item.kind == UiItem::Kind::Reset;
    if (!dir && !reset) return res;
    const ControlConfig before = e.config;
    ControlConfig& c = e.config;
    const int id = item.row;
    if (id >= 0 && id < 8) {
        e.slot = id;
        auto& list = e.choices[static_cast<std::size_t>(id)];
        auto& b = c.inputs[static_cast<std::size_t>(id)];
        if (reset) {
            b = InputBinding{};
        } else {
            const int n = static_cast<int>(list.size());
            const int cur = std::max(0, choice_index(list, b));
            b = list[static_cast<std::size_t>(((cur + dir) % n + n) % n)];
        }
    } else if (id >= kOptionBase && id < kEncoderBase) {
        switch (id - kOptionBase) {
        case 0: c.ignore = reset ? false : !c.ignore; break;
        case 1: c.invert = reset ? false : !c.invert; break;
        case 2: c.swap = reset ? false : !c.swap; break;
        case 3: c.step = reset ? 0 : ladder_step(c.step, dir); break;
        case 4: c.step2 = reset ? 0 : ladder_step(c.step2, dir); break;
        case 5: // global -> on -> off -> global
            if (reset) c.detent_steps.reset();
            else {
                const int s = !c.detent_steps ? 0 : *c.detent_steps ? 1 : 2;
                const int n = ((s + dir) % 3 + 3) % 3;
                if (n == 0) c.detent_steps.reset();
                else c.detent_steps = n == 1;
            }
            break;
        case 7: { // automatic -> groups... -> automatic
            if (reset || e.group_values.empty()) {
                c.group.reset();
                break;
            }
            const int n = static_cast<int>(e.group_values.size());
            int cur = 0;
            if (c.group)
                for (int i = 1; i < n; ++i)
                    if (e.group_values[static_cast<std::size_t>(i)] == *c.group) cur = i;
            const int next = ((cur + dir) % n + n) % n;
            if (next == 0) c.group.reset();
            else c.group = e.group_values[static_cast<std::size_t>(next)];
            break;
        }
        case 6: {
            if (reset) c.axis_max_rate_hz.reset();
            else {
                const SettingRow* r = setting_row("axis_turn.max_rate_hz");
                const double v = c.axis_max_rate_hz.value_or(g.axis_turn.max_rate_hz) + dir * (r ? r->step : 5);
                c.axis_max_rate_hz = std::clamp(v, r ? r->min : 1.0, r ? r->max : 100.0);
            }
            break;
        }
        default: break;
        }
    } else if (id >= kEncoderBase && id < kEncoderBase + static_cast<int>(std::size(kEncoderFields))) {
        const auto& f = kEncoderFields[id - kEncoderBase];
        auto& v = c.*(f.field);
        if (reset) v.reset();
        else if (const SettingRow* r = setting_row(f.key)) {
            const double base = v.value_or(r->get(g));
            const double next = std::round((base + dir * r->step) / r->step) * r->step;
            v = std::clamp(next, r->min, r->max);
        }
    } else if (id >= kTargetBase && id < kTargetBase + static_cast<int>(std::size(kTargetRows))) {
        const int k = id - kTargetBase;
        e.hand_area = k == 1 || k == 3;
        if (k < 2) {
            const TargetedBy by = k == 0 ? TargetedBy::Gaze : TargetedBy::Hands;
            const bool on = responds(c, e.gaze_only_selected, by);
            const bool standard = responds(ControlConfig{}, e.gaze_only_selected, by);
            set_responds(c, e.gaze_only_selected, by, reset ? standard : !on);
            if (reset && !c.ignore) (k == 0 ? c.gaze : c.hands).reset();
        } else {
            double& v = k == 2 ? c.gaze_size : c.hand_size;
            v = reset ? 1.0 : std::clamp(v + dir * 0.5, 1.0, kMaxResponseSize);
        }
    } else {
        return res;
    }
    ProfileEntry a, b;
    a.config = before;
    b.config = e.config;
    res.changed = profile_entry_text(a) != profile_entry_text(b);
    res.rebuild = res.changed && e.config.ignore != ignore_before;
    return res;
}

// --- Control list

namespace {
constexpr int kListTabTop = 6, kListTabBottom = 34, kSearchTop = 38, kModeTop = 64, kListRowsTop = 90, kListRowH = 24;
constexpr int kListButtonsTop = kListRowsTop + kListRows * kListRowH + 6;
constexpr int kRowResetL = 10, kRowResetR = 70, kEditL = 74, kEditR = 124, kGazeL = 128, kGazeR = 188, kHandsL = 192, kHandsR = 256,
              kNameL = 262;

char lc(char ch) { return static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); }
std::string lower(std::string s) {
    for (auto& ch : s) ch = lc(ch);
    return s;
}
// Case-insensitive helpers without allocations: the list page is rebuilt every frame while the
// window is open, for up to ~750 controls (a per-comparison lower() copy cost > 1 ms per frame).
bool iless(std::string_view a, std::string_view b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                        [](char x, char y) { return lc(x) < lc(y); });
}
/// needle must be lower case.
bool icontains(std::string_view hay, std::string_view needle) {
    return needle.empty() ||
           std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                       [](char x, char y) { return lc(x) == y; }) != hay.end();
}
bool customized(const Control& c) { return !config_is_default(c.config); }
bool responds(const Cockpit& cp, int control, TargetedBy by) {
    return vrknob::responds(cp.controls[static_cast<std::size_t>(control)].config, cp.gaze_only_selected, by);
}
int count_on(const Cockpit& cp, const std::vector<int>& controls, TargetedBy by) {
    return static_cast<int>(std::count_if(controls.begin(), controls.end(), [&](int c) { return responds(cp, c, by); }));
}
} // namespace

int list_window_height() { return kListButtonsTop + 30; }

std::string group_key(const ControlGroup& g) { return g.auto_title.empty() ? g.title() : g.auto_title; }

std::vector<int> list_controls(const Cockpit& cockpit, const ControlList& list) {
    std::vector<int> out;
    const std::string needle = lower(list.search);
    for (std::size_t i = 0; i < cockpit.controls.size(); ++i) {
        const Control& c = cockpit.controls[i];
        if (list.filter == ListFilter::Visible && !c.visible) continue;
        if (list.filter == ListFilter::Customized && !customized(c)) continue;
        const int ci = static_cast<int>(i);
        const bool gaze = responds(cockpit, ci, TargetedBy::Gaze);
        if (list.filter == ListFilter::Off && (gaze || responds(cockpit, ci, TargetedBy::Hands))) continue;
        if (list.filter == ListFilter::GazeOn && !gaze) continue;
        if (!icontains(c.label, needle)) continue;
        out.push_back(static_cast<int>(i));
    }
    std::stable_sort(out.begin(), out.end(), [&](int a, int b) {
        return iless(cockpit.controls[static_cast<std::size_t>(a)].label,
                     cockpit.controls[static_cast<std::size_t>(b)].label);
    });
    return out;
}

namespace {
/// Members of group g that pass the search.
std::vector<int> group_members(const Cockpit& cp, const ControlList& list, std::size_t g) {
    std::vector<int> out;
    const std::string needle = lower(list.search);
    for (int c : cp.groups[g].controls)
        if (icontains(cp.controls[static_cast<std::size_t>(c)].label, needle)) out.push_back(c);
    return out;
}
} // namespace

namespace {
/// The rows and the controls they stand for (collapsed groups included).
std::vector<ListRow> rows_and_controls(const Cockpit& cockpit, const ControlList& list, std::vector<int>& all) {
    std::vector<ListRow> rows;
    all.clear();
    if (list.filter != ListFilter::Groups) {
        all = list_controls(cockpit, list);
        for (int c : all) rows.push_back({-1, c});
        return rows;
    }
    for (std::size_t g = 0; g < cockpit.groups.size(); ++g) {
        const auto members = group_members(cockpit, list, g);
        if (members.empty()) continue;
        all.insert(all.end(), members.begin(), members.end());
        rows.push_back({static_cast<int>(g), -1});
        if (!list.search.empty() || list.expanded.contains(group_key(cockpit.groups[g])))
            for (int c : members) rows.push_back({static_cast<int>(g), c});
    }
    return rows;
}
} // namespace

std::vector<ListRow> list_rows(const Cockpit& cockpit, const ControlList& list) {
    std::vector<int> all;
    return rows_and_controls(cockpit, list, all);
}

void scroll_list(ControlList& list, const Cockpit& cockpit, int rows) {
    const int n = static_cast<int>(list_rows(cockpit, list).size());
    list.scroll = std::clamp(list.scroll + rows, 0, std::max(0, n - kListRows));
}

std::vector<UiItem> control_list_page(const Cockpit& cockpit, const ControlList& list, const std::string& search_text) {
    std::vector<UiItem> items;
    static const char* filters[] = {"All", "Visible", "Customized", "Off", "Groups", "Gaze on"};
    constexpr int kTabs = 6;
    const int tab_w = (kListWidth - 20) / kTabs;
    for (int f = 0; f < kTabs; ++f) {
        UiItem t;
        t.kind = UiItem::Kind::Tab;
        t.rect = {10 + f * tab_w + 2, kListTabTop, 10 + (f + 1) * tab_w - 2, kListTabBottom};
        t.text = filters[f];
        t.group = f;
        t.active = static_cast<int>(list.filter) == f;
        items.push_back(std::move(t));
    }
    std::vector<int> all;
    const auto rows = rows_and_controls(cockpit, list, all);
    const int total = static_cast<int>(all.size());
    const int n = static_cast<int>(rows.size());
    const int first = std::clamp(list.scroll, 0, std::max(0, n - kListRows));
    // "gaze 3/12": how many respond; armed: what the second click does.
    auto all_text = [&](ListAction a, int group, const std::vector<int>& controls, TargetedBy by) {
        const int on = count_on(cockpit, controls, by), count = static_cast<int>(controls.size());
        if (list.armed == static_cast<int>(a) && list.armed_group == group)
            return std::format("{}? {}", on == count ? "all off" : "all on", on == count ? count : count - on);
        return std::format("{} {}/{}", by == TargetedBy::Gaze ? "gaze" : "hands", on, count);
    };
    auto top_button = [&](int l, int r, ListAction a, std::string text) {
        UiItem it{UiItem::Kind::Run, {l, kSearchTop, r, kSearchTop + 22}, std::move(text)};
        it.group = static_cast<int>(a);
        it.active = list.armed == static_cast<int>(a) && list.armed_group < 0;
        items.push_back(std::move(it));
    };
    top_button(286, 396, ListAction::GazeAll, all_text(ListAction::GazeAll, -1, all, TargetedBy::Gaze));
    top_button(400, 510, ListAction::HandsAll, all_text(ListAction::HandsAll, -1, all, TargetedBy::Hands));
    top_button(514, kListWidth - 10, ListAction::Search, "search");
    const std::string what = list.filter == ListFilter::Groups ? std::format("{} lines, {} controls", n, total)
                                                               : std::format("{}-{} of {}", n ? first + 1 : 0,
                                                                             std::min(n, first + kListRows), n);
    items.push_back({UiItem::Kind::Label,
                     {10, kSearchTop, 282, kSearchTop + 22},
                     what + (search_text.empty() ? std::string() : "  " + search_text)});
    // Gaze mode of this aircraft.
    const bool only = cockpit.gaze_only_selected;
    const auto selected = std::count_if(cockpit.controls.begin(), cockpit.controls.end(), [&](const Control& c) {
        return vrknob::responds(c.config, only, TargetedBy::Gaze);
    });
    items.push_back({UiItem::Kind::Label,
                     {10, kModeTop, 396, kModeTop + 22},
                     !only          ? "The gaze picks every control, except those switched off"
                     : selected > 0 ? std::format("The gaze picks only the selected controls ({})", selected)
                                    : std::string("No control selected yet: switch \"gaze\" on below")});
    UiItem mode{UiItem::Kind::Run, {400, kModeTop, kListWidth - 10, kModeTop + 22},
                only ? "gaze: only selected controls" : "gaze: all controls"};
    mode.group = static_cast<int>(ListAction::GazeMode);
    mode.active = only;
    items.push_back(std::move(mode));
    int y = kListRowsTop;
    for (int k = first; k < std::min(n, first + kListRows); ++k) {
        const ListRow& row = rows[static_cast<std::size_t>(k)];
        const int b = y + kListRowH - 3;
        auto button = [&](int l, int r, ListAction a, std::string text, int id, bool active = false) {
            UiItem it{UiItem::Kind::Run, {l, y, r, b}, std::move(text), id};
            it.group = static_cast<int>(a);
            it.active = active;
            items.push_back(std::move(it));
        };
        if (row.control < 0) { // group header
            const auto& g = cockpit.groups[static_cast<std::size_t>(row.group)];
            const auto members = group_members(cockpit, list, static_cast<std::size_t>(row.group));
            const bool open = !list.search.empty() || list.expanded.contains(group_key(g));
            button(kRowResetL, kRowResetR, ListAction::GroupToggle, open ? "close" : "open", row.group);
            UiItem title{UiItem::Kind::Text, {kEditL, y, 402, b},
                         fit(g.title(), 46) + std::format(" ({})", members.size()),
                         -1};
            title.active = true;
            items.push_back(std::move(title));
            button(406, 470, ListAction::GroupRename, "rename", row.group);
            const auto armed = [&](ListAction a) {
                return list.armed == static_cast<int>(a) && list.armed_group == row.group;
            };
            button(474, 550, ListAction::GroupGazeAll,
                   all_text(ListAction::GroupGazeAll, row.group, members, TargetedBy::Gaze), row.group,
                   armed(ListAction::GroupGazeAll));
            button(554, kListWidth - 10, ListAction::GroupHandsAll,
                   all_text(ListAction::GroupHandsAll, row.group, members, TargetedBy::Hands), row.group,
                   armed(ListAction::GroupHandsAll));
        } else {
            const int ci = row.control;
            const Control& c = cockpit.controls[static_cast<std::size_t>(ci)];
            if (customized(c)) button(kRowResetL, kRowResetR, ListAction::Reset, "reset", ci);
            button(kEditL, kEditR, ListAction::Edit, "edit", ci);
            const bool gaze = responds(cockpit, ci, TargetedBy::Gaze), hands = responds(cockpit, ci, TargetedBy::Hands);
            button(kGazeL, kGazeR, ListAction::Gaze, gaze ? "gaze on" : "gaze off", ci, gaze);
            button(kHandsL, kHandsR, ListAction::Hands, hands ? "hands on" : "hands off", ci, hands);
            const bool indent = row.group >= 0;
            UiItem name{UiItem::Kind::Text, {kNameL, y, kListWidth - 10, b},
                        (indent ? "    " : "") + fit(c.label, indent ? 48 : 52) + (c.visible ? "" : "  (hidden)"), ci};
            name.active = customized(c);
            items.push_back(std::move(name));
        }
        y += kListRowH;
    }
    const int w = (kListWidth - 20) / 5;
    const std::pair<ListAction, const char*> nav[] = {{ListAction::PageUp, "page up"},
                                                      {ListAction::Up, "up"},
                                                      {ListAction::Down, "down"},
                                                      {ListAction::PageDown, "page down"},
                                                      {ListAction::Close, "close"}};
    for (int i = 0; i < 5; ++i) {
        UiItem it{UiItem::Kind::Run, {10 + i * w + 2, kListButtonsTop, 10 + (i + 1) * w - 2, kListButtonsTop + 24},
                  nav[i].second};
        it.group = static_cast<int>(nav[i].first);
        items.push_back(std::move(it));
    }
    return items;
}

ListClick click_list(ControlList& list, const Cockpit& cockpit, const UiItem& item) {
    ListClick res;
    const int armed = list.armed, armed_group = list.armed_group;
    list.armed = 0; // any click disarms
    list.armed_group = -1;
    if (item.kind == UiItem::Kind::Tab) {
        list.filter = static_cast<ListFilter>(item.group);
        list.scroll = 0;
        return res;
    }
    if (item.kind != UiItem::Kind::Run) return res;
    // Switch a set of controls: on, or off if all are on; more than kListConfirmAbove need a second click.
    auto set_all = [&](const std::vector<int>& controls, int group) {
        const TargetedBy by = item.group == static_cast<int>(ListAction::GazeAll) ||
                                      item.group == static_cast<int>(ListAction::GroupGazeAll)
                                  ? TargetedBy::Gaze
                                  : TargetedBy::Hands;
        if (static_cast<int>(controls.size()) > kListConfirmAbove && (armed != item.group || armed_group != group)) {
            list.armed = item.group;
            list.armed_group = group;
            return;
        }
        res.action = static_cast<ListAction>(item.group);
        res.group = group;
        res.on = count_on(cockpit, controls, by) < static_cast<int>(controls.size());
        for (int c : controls)
            if (responds(cockpit, c, by) != res.on) res.controls.push_back(c);
    };
    const bool valid_group = item.row >= 0 && static_cast<std::size_t>(item.row) < cockpit.groups.size();
    switch (static_cast<ListAction>(item.group)) {
    case ListAction::PageUp: scroll_list(list, cockpit, -kListRows); break;
    case ListAction::Up: scroll_list(list, cockpit, -1); break;
    case ListAction::Down: scroll_list(list, cockpit, 1); break;
    case ListAction::PageDown: scroll_list(list, cockpit, kListRows); break;
    case ListAction::Search: res.action = ListAction::Search; break;
    case ListAction::GazeAll:
    case ListAction::HandsAll: {
        std::vector<int> all;
        rows_and_controls(cockpit, list, all);
        set_all(all, -1);
        break;
    }
    case ListAction::GazeMode:
        res.action = ListAction::GazeMode;
        res.on = !cockpit.gaze_only_selected;
        break;
    case ListAction::GroupGazeAll:
    case ListAction::GroupHandsAll:
        if (valid_group) set_all(group_members(cockpit, list, static_cast<std::size_t>(item.row)), item.row);
        break;
    case ListAction::GroupToggle:
        if (valid_group) {
            const std::string key = group_key(cockpit.groups[static_cast<std::size_t>(item.row)]);
            if (!list.expanded.erase(key)) list.expanded.insert(key);
            scroll_list(list, cockpit, 0); // keep the scroll position valid
        }
        break;
    case ListAction::GroupRename:
        if (valid_group) {
            res.action = ListAction::GroupRename;
            res.group = item.row;
            res.text = cockpit.groups[static_cast<std::size_t>(item.row)].name;
        }
        break;
    case ListAction::Close: res.action = ListAction::Close; break;
    case ListAction::Gaze:
    case ListAction::Hands:
        if (item.row < 0 || static_cast<std::size_t>(item.row) >= cockpit.controls.size()) break;
        res.on = !responds(cockpit, item.row,
                           item.group == static_cast<int>(ListAction::Gaze) ? TargetedBy::Gaze : TargetedBy::Hands);
        [[fallthrough]];
    case ListAction::Edit:
    case ListAction::Reset:
        res.action = static_cast<ListAction>(item.group);
        res.control = item.row;
        break;
    default: break;
    }
    return res;
}

} // namespace vrknob
