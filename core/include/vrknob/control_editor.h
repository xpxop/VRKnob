#pragma once
// The control editor (M5b), sim-independent: edits one control's profile entry in a window that
// works with the VR laser and the mouse. Pages:
//   Inputs   the 8 inputs (cw ... push_right); "<" ">" cycle through: default, none, every action
//            the model offers for this control (all 8 default bindings, every command of every part)
//            and anything typed in; "default" resets the input.
//   Options  ignore, invert, swap (cw/ccw <-> cw2/ccw2), step, step2, detent steps, axis speed
//   Encoder  per-control encoder overrides (unset = global setting)
// Changes are applied to the live control by the plugin and saved into profiles/<acf>.json
// (upsert_profile_entry). An entry that changes nothing is removed from the file.

#include "vrknob/actuator.h"
#include "vrknob/cockpit.h"
#include "vrknob/profile.h"
#include "vrknob/settings.h"
#include "vrknob/settings_ui.h"

#include <array>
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

/// Run-button ids (UiItem::group of Kind::Run items).
enum class EditorAction { None = 0, Type = 1, Undo = 2, Remove = 3, Close = 4 };

/// Items of the current page. `global` supplies the values shown for unset overrides.
std::vector<UiItem> editor_page(const ControlEditor& e, const Settings& global, int hover_row);

struct EditorClick {
    bool changed = false;  ///< config changed: apply and save
    bool rebuild = false;  ///< ... and the cockpit must be rebuilt (ignore changed)
    EditorAction action = EditorAction::None; ///< Type / Close for the window
};
EditorClick click_editor(ControlEditor& e, const Settings& global, const UiItem& item);

// --- "Edit all controls" list: every control of the aircraft, scrollable, with per row
//     [reset] (only if customized)  [edit]  [ignore on/off]  name

enum class ListFilter { All = 0, Visible = 1, Customized = 2, Ignored = 3 };

struct ControlList {
    int scroll = 0;     ///< first shown position in the filtered list
    ListFilter filter = ListFilter::All;
    std::string search; ///< case-insensitive substring of the label ("" = all)
    /// "ignore all" / "activate all" on more than kListConfirmAbove controls needs a second click.
    int armed = 0;      ///< 0, or the ListAction waiting for the confirming click
};
inline constexpr int kListConfirmAbove = 20;

/// Control indices shown by the list, sorted by label (case-insensitive), then index.
std::vector<int> list_controls(const Cockpit& cockpit, const ControlList& list);

inline constexpr int kListWidth = 640;
inline constexpr int kListRows = 16;
int list_window_height();

/// Run-button ids of the list (UiItem::group); per-control buttons carry the control in UiItem::row.
enum class ListAction { None = 0, Edit = 1, Reset = 2, Ignore = 3, PageUp = 10, Up = 11, Down = 12, PageDown = 13,
                        Search = 14, Close = 15, IgnoreAll = 16, ActivateAll = 17 };

/// `search_text`: shown in the search line (e.g. the text being typed).
std::vector<UiItem> control_list_page(const Cockpit& cockpit, const ControlList& list, const std::string& search_text);

struct ListClick {
    ListAction action = ListAction::None;
    int control = -1;          ///< Edit / Reset / Ignore
    std::vector<int> controls; ///< IgnoreAll / ActivateAll: the shown controls whose state changes
};
/// Handles tabs (filters) and scrolling itself; returns what the plugin has to do.
ListClick click_list(ControlList& list, const Cockpit& cockpit, const UiItem& item);
void scroll_list(ControlList& list, const Cockpit& cockpit, int rows);

} // namespace vrknob
