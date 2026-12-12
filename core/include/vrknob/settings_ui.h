// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// The settings window (M5a), sim-independent: which settings it shows, how a click changes them,
// and where everything sits. The plugin only draws the items and forwards mouse clicks.
//
// Every key of settings.json has a row (a unit test checks this), grouped into pages (tabs).
// Numbers step with -/+ within a range, booleans toggle, choices cycle, colours cycle presets
// (their alpha is a separate number row). Each row has a "default" button.

#include "vrknob/settings.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace vrknob {

enum class RowKind { Number, Bool, Choice, Color, Command };

struct SettingRow {
    std::string key;   ///< settings.json key; sub-values "axis_turn.deadzone", "focus_color.a"
    std::string group; ///< page (tab)
    std::string label;
    std::string help;  ///< one line, shown while the mouse/laser is over the row
    RowKind kind = RowKind::Number;
    double step = 1, min = 0, max = 1;  ///< Number
    std::vector<std::string> choices;   ///< Choice: names as in settings.json
    std::string command;                ///< Command: X-Plane command the button runs
    bool rebuild = false; ///< the overlay objects must be rebuilt to apply a change
    bool cockpit = false; ///< ... and the cockpit too (the gaze scene and controls depend on it)
    /// Shown on its page only while this returns true (empty: always); e.g. the look rows of the
    /// look being edited, the rows the chosen highlight style uses.
    std::function<bool(const Settings&)> shown;
    /// Shown greyed out and not changeable while this returns false (empty: always enabled); e.g.
    /// the ring gap while the ring size is absolute.
    std::function<bool(const Settings&)> enabled;

    std::function<double(const Settings&)> get;     ///< Number / Bool (0/1) / Choice (index)
    std::function<void(Settings&, double)> set;
};

const std::vector<SettingRow>& setting_rows();
/// Page names in display order.
const std::vector<std::string>& setting_groups();

/// Value as shown in the window ("1.50", "on", "push_to_lock", "light blue 0.15", ...).
std::string row_value_text(const Settings& s, const SettingRow& row);
bool row_is_default(const Settings& s, const SettingRow& row);
/// -/+ (dir = -1 / +1): numbers step and clamp, booleans toggle, choices and colours cycle.
/// Choosing an encoder preset sets the encoder values of that preset.
void adjust_row(Settings& s, const SettingRow& row, int dir);
void reset_row(Settings& s, const SettingRow& row);

/// Colour presets offered by colour rows (alpha is kept when cycling).
struct ColorPreset {
    const char* name;
    float r, g, b;
};
const std::vector<ColorPreset>& color_presets();

// --- Layout: window coordinates with x to the right and y downwards from the top-left corner.

struct UiRect {
    int l = 0, t = 0, r = 0, b = 0;
    [[nodiscard]] bool contains(int x, int y) const { return x >= l && x < r && y >= t && y < b; }
};

struct UiItem {
    enum class Kind { Tab, Label, Value, Minus, Plus, Reset, Run, Help, Text }; ///< Text: left-aligned, blue if active
    Kind kind = Kind::Label;
    UiRect rect;
    std::string text;
    int row = -1;        ///< index into setting_rows() (-1: tabs, help line)
    int group = -1;      ///< Tab: page index
    bool active = false; ///< Tab: current page; Value: differs from the default
    bool disabled = false; ///< Label / Value of a row that is greyed out (SettingRow::enabled)
    [[nodiscard]] bool clickable() const {
        return kind == Kind::Tab || kind == Kind::Minus || kind == Kind::Plus || kind == Kind::Reset ||
               kind == Kind::Run;
    }
};

inline constexpr int kSettingsWidth = 720;
inline constexpr int kSettingsRowHeight = 26;

/// What the window knows beyond the settings: each hand's controller (XrControllerKind, 0 = none),
/// so the hand pages name its buttons ("Upper button (B)").
struct SettingsContext {
    std::uint32_t controller[2] = {0, 0};
};

/// Items of page `group`. `hover_row` selects the help text shown in the bottom line.
std::vector<UiItem> settings_page(const Settings& s, int group, int hover_row, const SettingsContext& ctx = {});
/// A row's label with the detected controller's button name where it applies.
std::string row_label(const SettingRow& row, const SettingsContext& ctx);
/// Window height that fits the longest page (with the most rows shown).
int settings_window_height();
/// Index of the clickable item at (x, y), -1 if none.
int hit_item(const std::vector<UiItem>& items, int x, int y);

/// What a click did.
struct ClickResult {
    bool changed = false;   ///< a setting changed (save it)
    bool rebuild = false;   ///< ... and the overlays must be rebuilt
    bool cockpit = false;   ///< ... and the cockpit too (SettingRow::cockpit)
    int group = -1;         ///< a tab was clicked: new page
    std::string key;        ///< the changed setting
    std::string command;    ///< a Run button: command to execute
};
ClickResult click_item(Settings& s, const UiItem& item);

} // namespace vrknob
