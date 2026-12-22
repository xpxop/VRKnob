// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Per-aircraft profiles: per-control overrides of how VRKnob treats a control.
// File: <plugin>/profiles/<acf file stem>.json, e.g. profiles/Cessna_172SP.json
//
// {
//   "version": 1,
//   "controls": [
//     { "match": "command_knob sim/radios/obs1_down sim/radios/obs1_up", "invert": true },
//     { "label": "Rotating beacon light - located on the tail",
//       "push": { "flip": "sim/cockpit2/switches/beacon_on" } },
//     { "match": "command sim/operation/slider_24", "ignore": true }
//   ]
// }
//
// An entry selects controls by "match" (the signature of any of the control's manipulators:
// "<type> <commands...> <datarefs...>", see manip_signature) and/or "label" (exact label of any
// part), optionally narrowed by "object" (substring of the OBJ file name). It applies to every
// control it selects; when several entries select a control, the last one wins.
//
// Per-control fields:
//   "ignore": true            the control is not a gaze target
//   "invert": true            swap cw/ccw (and cw2/ccw2)
//   "group": "name"           put the control into this group of the control list (a group title
//                             "Area | Side | Name" or just a name; a new group is created if needed)
//   "swap": true              exchange the turn channels: cw/ccw act as cw2/ccw2 and vice versa
//                             (e.g. heading on cw when the model puts it on the inner knob)
//   "detent_steps": bool      levers with detents move detent to detent (default: settings)
//   "axis_max_rate_hz": n     click rate at full stick deflection for this control (default: settings)
//   "step": n, "step2": n     per click: dataref delta for value knobs/levers, or how many times a
//                             command runs for command knobs (primary / secondary channel)
//   "accel_cutoff1_hz", "accel_cutoff2_hz", "accel_rate1_hz", "accel_rate2_hz",
//   "bounce_max_s", "bounce_ratio", "reverse_window_s", "hold_fast_s", "hold_rate_hz":
//                             encoder overrides for this control (see settings.json)
//   "cw" "ccw" "cw2" "ccw2" "push" "pull" "push_left" "push_right": input binding, one of
//   ("push2" is accepted as an older name of "pull")
//       "default" | "none"
//       { "command": "sim/..." }                      turn: once; push: held (begin/end)
//       { "dataref": "x", "add": d [, "min": a, "max": b, "wrap": true] }
//       { "dataref": "x", "set": v }
//       { "dataref": "x", "toggle": [v1, v2] }        v1 <-> v2
//       { "flip": "x" }                               run the control's own cw action if x is 0,
//                                                     else its ccw action (e.g. push on a rocker)
// Keys starting with "_" are ignored (templates use them for notes).
//
// Root key "aircraft": { "studio": "...", "author": "...", "name": "..." } (acf/_studio, _author,
// _name): the aircraft the profile is for. Profiles are found by .acf file name, but one whose studio
// or author differs from the loaded aircraft's is skipped (two developers may both ship "a321.acf");
// "name" is only for people reading the file. A profile without it is used for any aircraft with
// that file name and gets it on the next save (choose_profile()).
//
// Root key "group_names": { "<automatic group title>": "<new name>", ... } renames groups of the
// control list ("Pedestal | Captain | FMC1" -> "CDU left"); area and side stay.

#include "vrknob/acf.h"
#include "vrknob/obj8.h"

#include <filesystem>

#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vrknob {

/// Profile input slots: the turn inputs and the four buttons (vrknob/push, pull, push_left, push_right).
enum class InputSlot { Cw, Ccw, Cw2, Ccw2, Push, Pull, PushLeft, PushRight };
inline constexpr std::array<std::string_view, 8> kInputSlotNames{"cw",   "ccw",  "cw2",       "ccw2",
                                                                  "push", "pull", "push_left", "push_right"};

struct InputBinding {
    enum class Kind { Default, None, Command, Add, Set, Toggle, Flip };
    Kind kind = Kind::Default;
    std::string command;      ///< Command
    DataRef dataref;          ///< Add, Set, Toggle, Flip
    double value = 0;         ///< Add: delta; Set: value
    std::optional<double> min, max;
    bool wrap = false;        ///< Add: wrap within [min, max]
    double v1 = 0, v2 = 0;    ///< Toggle
};

/// What aims at a control: the gaze (head or eyes) or a VR controller.
enum class TargetedBy { Gaze, Hands };

inline constexpr double kMaxResponseSize = 5.0; ///< largest gaze_size / hand_size

struct ControlConfig {
    bool ignore = false; ///< off for the gaze and the hands
    /// Does the control respond to the gaze / the controllers? Unset: hands yes; gaze yes, or no
    /// when the profile says "gaze_only_selected". See responds() / set_responds().
    std::optional<bool> gaze, hands;
    /// Response area: factor on the control's radius for picking it (1 .. kMaxResponseSize).
    double gaze_size = 1, hand_size = 1;
    bool invert = false;
    bool swap = false;          ///< cw/ccw <-> cw2/ccw2 (applied before invert and bindings)
    double step = 0, step2 = 0; ///< 0 = manipulator default
    std::array<InputBinding, 8> inputs{};
    /// Encoder overrides (unset = global setting).
    std::optional<double> accel_cutoff1_hz, accel_cutoff2_hz, accel_rate1_hz, accel_rate2_hz;
    std::optional<double> bounce_max_s, bounce_ratio, reverse_window_s, hold_fast_s, hold_rate_hz;
    std::optional<bool> detent_steps; ///< override of Settings::detent_steps
    std::optional<double> axis_max_rate_hz; ///< override of the axes' max_rate_hz for this control
    std::optional<std::string> group;       ///< control list group (title or name), unset = automatic
    bool from_profile = false;  ///< set when a profile entry selected this control
};

/// True if the control can be picked by `by` (only_selected = Profile::gaze_only_selected).
bool responds(const ControlConfig& c, bool only_selected, TargetedBy by);
/// Switches it on or off. Values equal to the default stay unset, and off for both is stored as
/// "ignore", so profiles stay short.
void set_responds(ControlConfig& c, bool only_selected, TargetedBy by, bool on);

/// An added control ("add" in a profile entry): a gaze target VRKnob creates where the aircraft has
/// no manipulator, e.g. the ToLiss pushbuttons, which the aircraft plugin handles itself. It does
/// nothing by default; its inputs are bound to commands or datarefs like any other control.
struct AddedControl {
    std::array<double, 3> at{}; ///< centre, OBJ/cockpit frame (metres), as obj8dump prints centres
    double radius = 0;          ///< metres; 0 = Settings::added_control_radius_m
};
inline constexpr std::string_view kAddedMatch = "added"; ///< "match" (signature) of added controls

struct ProfileEntry {
    std::string match;  ///< manipulator signature, may be empty ("added" for added controls)
    std::string label;  ///< exact part label, may be empty
    std::string object; ///< substring of the OBJ file name, may be empty
    ControlConfig config;
    std::optional<AddedControl> add; ///< set: this entry creates the control (needs a label)
    int index = 0;      ///< position in the file (for messages)
};

struct Profile {
    std::optional<AircraftIdentity> aircraft; ///< "aircraft", unset in older profiles
    std::vector<ProfileEntry> entries;
    bool gaze_only_selected = false; ///< the gaze picks only controls with "gaze": true
    std::map<std::string, std::string> group_names; ///< automatic group title -> user name
    /// "dataref_values": values VRKnob uses instead of the sim's for hide/show and posing (by
    /// DataRef::to_string()), e.g. {"1-sim/vrManipsVisible": 0} keeps the ToLiss manipulators that
    /// the aircraft hides in VR targetable.
    std::map<std::string, double> dataref_values;
    /// "static_datarefs": geometry moved only by these datarefs counts as static for gaze occlusion
    /// (posed at the current value), e.g. the ToLiss "ckpt/panelsCheck" panel rotation (0 in flight)
    /// that would otherwise take the whole overhead panel out of the scene.
    std::vector<std::string> static_datarefs;
};

/// Parses a profile. Problems are appended to `warnings`; bad entries are skipped, not fatal.
/// Returns false only if the text is not valid JSON or not an object.
bool parse_profile(std::string_view text, Profile& out, std::vector<std::string>& warnings);

/// Binding <-> JSON text (the profile format of one input, e.g. `{"command": "sim/x"}`, `"none"`).
bool parse_binding_text(std::string_view text, InputBinding& out, std::string& error);
std::string binding_text(const InputBinding& b);
bool same_binding(const InputBinding& a, const InputBinding& b);

/// The JSON object of a profile entry: label, match, object and every field of `e.config` that
/// differs from the default (bindings other than "default").
std::string profile_entry_text(const ProfileEntry& e);
/// True if the config changes nothing (no field differs from the default).
bool config_is_default(const ControlConfig& c);

/// Profile file text with the entry for (e.label, e.match, e.object) replaced by `e` (keys
/// starting with "_" in the old entry are kept), or appended. If `e` changes nothing, the entry is
/// removed instead. `text` may be empty or invalid (a new profile is started). Comments are lost.
std::string upsert_profile_entry(std::string_view text, const ProfileEntry& e, const std::string& about);
/// The same for several entries in one pass (e.g. "ignore all" on hundreds of controls).
std::string upsert_profile_entries(std::string_view text, const std::vector<ProfileEntry>& entries,
                                   const std::string& about);
/// Profile file text with "gaze_only_selected" set (removed when false).
std::string set_gaze_only_selected(std::string_view text, bool on, const std::string& about);
/// Profile file text without the entry for (label, match, object). nullopt if `text` is invalid.
std::optional<std::string> remove_profile_entry(std::string_view text, const std::string& label,
                                                const std::string& match, const std::string& object);

/// Profile file text with group_names[auto_title] = name (an empty name removes the rename).
std::string set_group_name(std::string_view text, const std::string& auto_title, const std::string& name,
                           const std::string& about);

/// True if a profile made for `profile` may be used for an aircraft with identity `acf`: studio and
/// author equal (case and surrounding spaces ignored); an empty field in `profile` matches anything.
bool identity_matches(const AircraftIdentity& profile, const AircraftIdentity& acf);
/// The "aircraft" block of a profile text; nullopt if it has none (or the text is invalid).
std::optional<AircraftIdentity> profile_aircraft(std::string_view text);
/// Profile file text with "aircraft" set to `id` (placed after "version" when new).
std::string set_profile_aircraft(std::string_view text, const AircraftIdentity& id);

/// Which profile files an aircraft uses. Candidates are "<stem>.json" and "<stem> (<anything>).json"
/// in <plugin>/profiles (own, written by the editors) and <plugin>/profiles/community (shipped).
/// Own files are preferred to community ones; in each folder a file whose "aircraft" matches beats
/// one without "aircraft"; files made for another aircraft are skipped.
struct ProfileChoice {
    std::optional<std::filesystem::path> load; ///< the profile to read, if any
    bool community = false;                    ///< `load` is a community profile
    std::filesystem::path own;                 ///< where edits are saved
    std::optional<std::filesystem::path> seed; ///< community profile an own file starts as a copy of
    std::vector<std::string> skipped;          ///< messages about candidates made for other aircraft
};
/// The own file of a new profile is "<stem>.json", or "<stem> (<studio>).json" (author / name if the
/// studio is empty, then " 2", " 3", ...) when "<stem>.json" belongs to another aircraft.
ProfileChoice choose_profile(const std::filesystem::path& plugin_dir, std::string_view acf_stem,
                             const AircraftIdentity& id);
/// The name of a profile file for messages: "a321.json", "community/a321.json".
std::string profile_display_name(const ProfileChoice& c);

/// "<type> <commands...> <datarefs...>", e.g. "command_knob sim/autopilot/heading_up sim/autopilot/heading_down".
std::string manip_signature(const Manipulator& m);

} // namespace vrknob
