// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// The control editor (M5b), sim-independent: edits one control's profile entry in a window that
// works with the VR laser and the mouse. Pages:
//   Inputs   the 8 inputs (cw ... push_right); "<" ">" cycle through: default, none, every action
//            the model offers for this control (all 8 default bindings, every command of every part)
//            and anything typed in; "default" resets the input.
//   Options  ignore, invert, swap (cw/ccw <-> cw2/ccw2), step, step2, detent steps, axis speed
//   Encoder  per-control encoder overrides (unset = global setting)
//   Targeting  responds to the gaze / the hands, size of the response area for each
// Changes are applied to the live control by the plugin and saved into profiles/<acf>.json
// (upsert_profile_entry). An entry that changes nothing is removed from the file.

#include "vrknob/actuator.h"
#include "vrknob/cockpit.h"
#include "vrknob/profile.h"
#include "vrknob/settings.h"
#include "vrknob/settings_ui.h"

#include <array>
#include <set>
#include <optional>
#include <string>
#include <vector>

namespace vrknob {

struct ControlEditor {
    int control = -1;
    std::string title;                ///< control label (header)
    std::string label, match, object; ///< profile entry key (as in the template)
    ControlConfig config;             ///< being edited
    ControlConfig original;           ///< when the editor opened ("undo changes")
    std::array<std::vector<InputBinding>, 8> choices; ///< [0] default, [1] none, then the model's actions
    std::array<std::string, 8> model_text;            ///< what "default" does, short
    /// Group row: [0] = automatic, then every group of the list (value = group_key, title shown).
    std::vector<std::string> group_values, group_titles;
    std::string auto_group_title; ///< the control's automatic group
    std::optional<AddedControl> add; ///< set for added controls (rename / delete instead of remove entry)
    bool gaze_only_selected = false; ///< Cockpit::gaze_only_selected
    bool hand_area = false; ///< Targeting page: show the hands' response area (else the gaze's)
    int slot = 0; ///< selected input (receives a typed command)
    int page = 0;
};

ControlEditor open_editor(const Cockpit& cockpit, const AircraftModel& model, int control);
/// The profile entry of a control as it is now (key as in the template, current config).
ProfileEntry control_entry(const Cockpit& cockpit, int control);
/// The profile entry the editor writes.
ProfileEntry editor_entry(const ControlEditor& e);
/// Sets input `slot` to run `command` (adds it to the slot's choices).
void set_slot_command(ControlEditor& e, int slot, const std::string& command);

/// Short text of a binding for the window ("sim/x", "d +0.1 [0..1]", "nothing", ...).
std::string binding_short(const InputBinding& b);

const std::vector<std::string>& editor_pages();
int editor_window_height();
inline constexpr int kEditorWidth = 640;
inline constexpr int kTargetingPage = 3; ///< index in editor_pages()

/// Run-button ids (UiItem::group of Kind::Run items).
/// Rename: added controls only (the label is their identity). Remove deletes an added control.
enum class EditorAction { None = 0, Type = 1, Undo = 2, Remove = 3, Close = 4, Rename = 5 };

/// Items of the current page. `global` supplies the values shown for unset overrides.
std::vector<UiItem> editor_page(const ControlEditor& e, const Settings& global, int hover_row);

struct EditorClick {
    bool changed = false;  ///< config changed: apply and save
    bool rebuild = false;  ///< ... and the cockpit must be rebuilt (ignore changed)
    EditorAction action = EditorAction::None; ///< Type / Close / Rename for the window; Remove of an added control
    std::string text;                         ///< Rename: the new label
};
EditorClick click_editor(ControlEditor& e, const Settings& global, const UiItem& item);

// --- "Edit all controls" list: every control of the aircraft, scrollable, with per row
//     [reset] (only if customized)  [edit]  [gaze on/off]  [hands on/off]  name

/// Off: responds to neither the gaze nor the hands. GazeOn: responds to the gaze.
enum class ListFilter { All = 0, Visible = 1, Customized = 2, Off = 3, Groups = 4, GazeOn = 5 };

struct ControlList {
    int scroll = 0;     ///< first shown position in the filtered list
    ListFilter filter = ListFilter::All;
    std::string search; ///< case-insensitive substring of the label ("" = all)
    /// Switching more than kListConfirmAbove controls at once needs a second click.
    int armed = 0;      ///< 0, or the ListAction waiting for the confirming click
    int armed_group = -1; ///< ... for a group action: the group
    /// Groups view: expanded groups (keyed by ControlGroup::auto_title, else title). A search
    /// expands every group with a match.
    std::set<std::string> expanded;
};

/// One line of the list: a group header (group >= 0, control = -1) or a control.
struct ListRow {
    int group = -1;
    int control = -1;
};
/// The lines shown for `list` (Groups view: headers + members of expanded groups).
std::vector<ListRow> list_rows(const Cockpit& cockpit, const ControlList& list);
/// Key of a group in ControlList::expanded and in the profile's group_names.
std::string group_key(const ControlGroup& g);
inline constexpr int kListConfirmAbove = 20;

/// Control indices shown by the list, sorted by label (case-insensitive), then index.
std::vector<int> list_controls(const Cockpit& cockpit, const ControlList& list);

inline constexpr int kListWidth = 640;
inline constexpr int kListRows = 16;
int list_window_height();

/// Run-button ids of the list (UiItem::group); per-control buttons carry the control in UiItem::row.
/// The *All actions switch every shown control (of the group): on, or off if all are on already.
enum class ListAction { None = 0, Edit = 1, Reset = 2, Gaze = 3, Hands = 4, PageUp = 10, Up = 11, Down = 12, PageDown = 13,
                        Search = 14, Close = 15, GazeAll = 16, HandsAll = 17, GazeMode = 18,
                        GroupToggle = 20, GroupRename = 21, GroupGazeAll = 22, GroupHandsAll = 23 };

/// `search_text`: status shown in the top line (e.g. "search: fmc_" while typing).
std::vector<UiItem> control_list_page(const Cockpit& cockpit, const ControlList& list, const std::string& search_text);

struct ListClick {
    ListAction action = ListAction::None;
    int control = -1;          ///< Edit / Reset / Gaze / Hands
    int group = -1;            ///< Group* actions: index into Cockpit::groups
    std::vector<int> controls; ///< (Group)GazeAll / HandsAll: the controls whose state changes
    bool on = false;           ///< Gaze, Hands, *All: the new state; GazeMode: only selected controls
    std::string text;          ///< GroupRename: the new name (filled in by the window)
};
/// Handles tabs (filters) and scrolling itself; returns what the plugin has to do.
ListClick click_list(ControlList& list, const Cockpit& cockpit, const UiItem& item);
void scroll_list(ControlList& list, const Cockpit& cockpit, int rows);

} // namespace vrknob
