// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Control editor (M5b): profile writers, the editor model and the "swap" option.

#include "vrknob/actuator.h"
#include "vrknob/control_editor.h"
#include "vrknob/profile.h"
#include "vrknob/resolver.h"
#include "vrknob/cockpit.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <format>

using namespace vrknob;

TEST_CASE("profile writers: bindings, upsert and remove") {
    for (const char* t : {R"("none")", R"("default")", R"({"command": "sim/a"})", R"({"flip": "d[2]"})",
                          R"({"dataref": "d", "set": 2.5})", R"({"dataref": "d", "toggle": [0, 1]})",
                          R"({"dataref": "d", "add": -0.1, "min": 0, "max": 1, "wrap": true})"}) {
        InputBinding a, b;
        std::string err;
        REQUIRE_MESSAGE(parse_binding_text(t, a, err), t);
        REQUIRE(parse_binding_text(binding_text(a), b, err));
        CHECK_MESSAGE(same_binding(a, b), t);
    }
    InputBinding bad;
    std::string err;
    CHECK_FALSE(parse_binding_text("{\"dataref\": \"d\"}", bad, err));

    ProfileEntry e;
    e.label = "Knob";
    e.match = "command_knob sim/up sim/dn";
    CHECK(config_is_default(e.config));
    e.config.swap = true;
    e.config.inputs[static_cast<std::size_t>(InputSlot::Push)].kind = InputBinding::Kind::Command;
    e.config.inputs[static_cast<std::size_t>(InputSlot::Push)].command = "sim/push";
    CHECK_FALSE(config_is_default(e.config));

    // New file.
    std::string text = upsert_profile_entry("", e, "about");
    CHECK(text.find("\"_about\": \"about\"") < text.find("\"controls\""));
    CHECK(text.find("\"label\": \"Knob\"") < text.find("\"swap\": true")); // key order kept
    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(text, p, w));
    CHECK(w.empty());
    REQUIRE(p.entries.size() == 1);
    CHECK(p.entries[0].config.swap);
    CHECK(p.entries[0].config.inputs[4].command == "sim/push");

    // Replace in place, keep notes and other entries.
    const std::string existing = R"({ // comment
      "version": 1,
      "controls": [
        { "label": "Other", "invert": true },
        { "_note": "mine", "label": "Knob", "match": "command_knob sim/up sim/dn", "invert": true }
      ] })";
    text = upsert_profile_entry(existing, e, "about");
    p = {};
    REQUIRE(parse_profile(text, p, w));
    REQUIRE(p.entries.size() == 2);
    CHECK(p.entries[0].label == "Other");
    CHECK_FALSE(p.entries[1].config.invert); // replaced, not merged
    CHECK(p.entries[1].config.swap);
    CHECK(text.find("\"_note\": \"mine\"") != std::string::npos);

    // An entry that changes nothing is removed.
    ProfileEntry plain = e;
    plain.config = {};
    text = upsert_profile_entry(text, plain, "about");
    p = {};
    REQUIRE(parse_profile(text, p, w));
    CHECK(p.entries.size() == 1);
    CHECK(remove_profile_entry(existing, "Other", "", "").value().find("Other") == std::string::npos);
    CHECK_FALSE(remove_profile_entry("nope", "a", "b", "").has_value());
}

TEST_CASE("control editor: Zibo MCP heading knob" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf", model));
    const Settings s;
    Cockpit cp = build_cockpit(model, zero_value, s);
    int mcp = -1;
    for (std::size_t i = 0; i < cp.controls.size(); ++i)
        if (cp.controls[i].label == "Bank Angle" && cp.controls[i].secondary >= 0) mcp = static_cast<int>(i);
    REQUIRE(mcp >= 0);

    ControlEditor ed = open_editor(cp, model, mcp);
    CHECK(ed.match == "command_switch_left_right laminar/B738/autopilot/bank_angle_up laminar/B738/autopilot/bank_angle_dn");
    CHECK(ed.model_text[0] == "laminar/B738/autopilot/bank_angle_up");
    auto has = [](const std::vector<InputBinding>& l, const char* cmd) {
        return std::any_of(l.begin(), l.end(), [&](const InputBinding& b) { return b.command == cmd; });
    };
    CHECK(has(ed.choices[0], "laminar/B738/autopilot/heading_up"));
    CHECK(has(ed.choices[0], "laminar/B738/autopilot/heading_dn"));
    CHECK(ed.choices[0][0].kind == InputBinding::Kind::Default);
    CHECK(ed.choices[0][1].kind == InputBinding::Kind::None);
    CHECK(ed.choices[0][2].command == "laminar/B738/autopilot/bank_angle_up"); // own default first

    // Layout: every page fits and nothing clickable overlaps.
    for (int page = 0; page < static_cast<int>(editor_pages().size()); ++page) {
        ed.page = page;
        const auto items = editor_page(ed, s, -1);
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& r = items[i].rect;
            CHECK((r.l >= 0 && r.r <= kEditorWidth && r.t >= 0 && r.b <= editor_window_height() && r.l < r.r));
            if (!items[i].clickable()) continue;
            for (std::size_t j = i + 1; j < items.size(); ++j)
                if (items[j].clickable()) {
                    const auto& o = items[j].rect;
                    CHECK_FALSE((r.l < o.r && o.l < r.r && r.t < o.b && o.t < r.b));
                }
        }
    }

    // Options page: swap on.
    ed.page = 1;
    auto items = editor_page(ed, s, -1);
    auto find = [&](UiItem::Kind k, int row) {
        return *std::find_if(items.begin(), items.end(), [&](const UiItem& it) { return it.kind == k && it.row == row; });
    };
    EditorClick r = click_editor(ed, s, find(UiItem::Kind::Plus, 102));
    CHECK(r.changed);
    CHECK_FALSE(r.rebuild);
    CHECK(ed.config.swap);
    r = click_editor(ed, s, find(UiItem::Kind::Plus, 103)); // step: model -> 1
    CHECK(ed.config.step == 1);
    click_editor(ed, s, find(UiItem::Kind::Plus, 103));
    CHECK(ed.config.step == 2);
    click_editor(ed, s, find(UiItem::Kind::Reset, 103));
    CHECK(ed.config.step == 0);
    click_editor(ed, s, find(UiItem::Kind::Plus, 105)); // detents: global -> on
    CHECK(ed.config.detent_steps == true);
    click_editor(ed, s, find(UiItem::Kind::Plus, 106));
    CHECK(ed.config.axis_max_rate_hz == doctest::Approx(55.0));
    r = click_editor(ed, s, find(UiItem::Kind::Plus, 100)); // ignore needs a rebuild
    CHECK(r.rebuild);
    click_editor(ed, s, find(UiItem::Kind::Plus, 100));

    // Encoder page: an override starts from the global value.
    ed.page = 2;
    items = editor_page(ed, s, -1);
    click_editor(ed, s, find(UiItem::Kind::Plus, 207)); // hold_fast_s 0.4 -> 0.45
    CHECK(ed.config.hold_fast_s == doctest::Approx(0.45));

    // Targeting page: gaze and hands on/off, sizes.
    ed.page = kTargetingPage;
    items = editor_page(ed, s, -1);
    CHECK(find(UiItem::Kind::Value, 300).text == "on");
    r = click_editor(ed, s, find(UiItem::Kind::Plus, 300));
    CHECK((r.changed && !r.rebuild && ed.config.gaze == false));
    r = click_editor(ed, s, find(UiItem::Kind::Plus, 301)); // both off = ignore (rebuild)
    CHECK((r.rebuild && ed.config.ignore && ed.hand_area));
    r = click_editor(ed, s, find(UiItem::Kind::Reset, 301));
    CHECK((r.rebuild && !ed.config.ignore && ed.config.gaze == false && !ed.config.hands));
    click_editor(ed, s, find(UiItem::Kind::Reset, 300));
    CHECK(!ed.config.gaze);
    for (int k = 0; k < 20; ++k) click_editor(ed, s, find(UiItem::Kind::Plus, 302));
    CHECK((ed.config.gaze_size == kMaxResponseSize && ed.config.hand_size == 1 && !ed.hand_area));
    click_editor(ed, s, find(UiItem::Kind::Minus, 303));
    CHECK(ed.config.hand_size == 1);
    click_editor(ed, s, find(UiItem::Kind::Reset, 302));
    CHECK(ed.config.gaze_size == 1);
    ed.gaze_only_selected = true; // off by default now
    items = editor_page(ed, s, -1);
    CHECK(find(UiItem::Kind::Value, 300).text == "off");
    click_editor(ed, s, find(UiItem::Kind::Plus, 300));
    CHECK(ed.config.gaze == true);
    click_editor(ed, s, find(UiItem::Kind::Reset, 300));
    CHECK(!ed.config.gaze);
    ed.gaze_only_selected = false;

    // Inputs page: cycle push through the choices, type a command, reset.
    ed.page = 0;
    items = editor_page(ed, s, -1);
    click_editor(ed, s, find(UiItem::Kind::Plus, 4)); // default -> none
    CHECK(ed.config.inputs[4].kind == InputBinding::Kind::None);
    CHECK(ed.slot == 4);
    click_editor(ed, s, find(UiItem::Kind::Plus, 4));
    CHECK(ed.config.inputs[4].kind == InputBinding::Kind::Command);
    click_editor(ed, s, find(UiItem::Kind::Minus, 4));
    click_editor(ed, s, find(UiItem::Kind::Minus, 4)); // back to default
    CHECK(ed.config.inputs[4].kind == InputBinding::Kind::Default);
    set_slot_command(ed, 4, "sim/autopilot/heading_sync");
    CHECK(ed.config.inputs[4].command == "sim/autopilot/heading_sync");
    const auto typed = std::find_if(items.begin(), items.end(), [](const UiItem& it) {
        return it.kind == UiItem::Kind::Run && it.group == static_cast<int>(EditorAction::Type);
    });
    REQUIRE(typed != items.end());
    CHECK(click_editor(ed, s, *typed).action == EditorAction::Type);

    // Saved entry selects the control again, and swap puts heading on cw.
    const std::string text = upsert_profile_entry("", editor_entry(ed), "about");
    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(text, p, w));
    CHECK(w.empty());
    const Cockpit cp2 = build_cockpit(model, zero_value, s, &p);
    const Control& c2 = cp2.controls[static_cast<std::size_t>(mcp)];
    CHECK(c2.config.swap);
    CHECK(c2.config.inputs[4].command == "sim/autopilot/heading_sync");
    const auto acts = plan_input(c2, model, Channel::Primary, Input::Cw, s.concentric_primary, -1, zero_value);
    REQUIRE(acts.size() == 1);
    CHECK(acts[0].command == "laminar/B738/autopilot/heading_up");
    CHECK(plan_input(c2, model, Channel::Secondary, Input::Ccw, s.concentric_primary, -1, zero_value)[0].command ==
          "laminar/B738/autopilot/bank_angle_dn");

    // Undo / remove.
    const auto undo = std::find_if(items.begin(), items.end(), [](const UiItem& it) {
        return it.kind == UiItem::Kind::Run && it.group == static_cast<int>(EditorAction::Undo);
    });
    r = click_editor(ed, s, *undo);
    CHECK(r.changed);
    CHECK(config_is_default(ed.config));
    ed.config.invert = true;
    const auto remove = std::find_if(items.begin(), items.end(), [](const UiItem& it) {
        return it.kind == UiItem::Kind::Run && it.group == static_cast<int>(EditorAction::Remove);
    });
    click_editor(ed, s, *remove);
    CHECK(config_is_default(ed.config));
}

TEST_CASE("control list: filters, search, scrolling and row buttons" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf", model));
    const Settings s;
    Cockpit cp = build_cockpit(model, zero_value, s);
    ControlList list;
    const auto all = list_controls(cp, list);
    CHECK(all.size() == cp.controls.size());
    for (std::size_t i = 1; i < all.size(); ++i) { // sorted by label, case-insensitive
        std::string a = cp.controls[static_cast<std::size_t>(all[i - 1])].label, b = cp.controls[static_cast<std::size_t>(all[i])].label;
        for (auto* t : {&a, &b})
            for (auto& ch : *t) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        CHECK(a <= b);
    }
    list.filter = ListFilter::Visible;
    CHECK(list_controls(cp, list).size() < all.size());
    list.filter = ListFilter::All;
    list.search = "wIPer";
    CHECK(list_controls(cp, list).size() == 2);
    list.search.clear();

    // Customize one control: it shows a reset button and is in the "Customized" filter.
    const int wiper = [&] {
        for (std::size_t i = 0; i < cp.controls.size(); ++i)
            if (cp.controls[i].label == "Wipers") return static_cast<int>(i);
        return -1;
    }();
    REQUIRE(wiper >= 0);
    list.search = "wiper";
    auto items = control_list_page(cp, list, "");
    auto count = [&](ListAction a) {
        return std::count_if(items.begin(), items.end(), [&](const UiItem& it) {
            return it.kind == UiItem::Kind::Run && it.group == static_cast<int>(a) && it.row >= 0;
        });
    };
    CHECK(count(ListAction::Edit) == 2);
    CHECK(count(ListAction::Reset) == 0);
    cp.controls[static_cast<std::size_t>(wiper)].config.ignore = true;
    items = control_list_page(cp, list, "");
    CHECK(count(ListAction::Reset) == 1);
    const auto ign = std::find_if(items.begin(), items.end(), [&](const UiItem& it) {
        return it.group == static_cast<int>(ListAction::Gaze) && it.row == wiper;
    });
    REQUIRE(ign != items.end());
    CHECK(ign->text == "gaze off");
    ListClick r = click_list(list, cp, *ign);
    CHECK(r.action == ListAction::Gaze);
    CHECK(r.on);
    CHECK(r.control == wiper);
    ProfileEntry e = control_entry(cp, wiper);
    CHECK(e.config.ignore);
    CHECK(e.match == "command_knob laminar/B738/knob/right_wiper_up laminar/B738/knob/right_wiper_dn");
    list.search.clear();
    list.filter = ListFilter::Customized;
    CHECK(list_controls(cp, list) == std::vector<int>{wiper});
    list.filter = ListFilter::Off;
    CHECK(list_controls(cp, list).size() == 1);
    list.filter = ListFilter::GazeOn;
    CHECK(list_controls(cp, list).size() == all.size() - 1);
    // Only selected controls: the filter shows the selection.
    cp.gaze_only_selected = true;
    CHECK(list_controls(cp, list).empty());
    cp.controls[static_cast<std::size_t>(wiper)].config = {};
    cp.controls[static_cast<std::size_t>(wiper)].config.gaze = true;
    CHECK(list_controls(cp, list) == std::vector<int>{wiper});
    items = control_list_page(cp, list, "");
    const auto mode = std::find_if(items.begin(), items.end(), [](const UiItem& it) {
        return it.kind == UiItem::Kind::Run && it.group == static_cast<int>(ListAction::GazeMode);
    });
    REQUIRE(mode != items.end());
    CHECK(mode->text == "gaze: only selected controls");
    r = click_list(list, cp, *mode);
    CHECK((r.action == ListAction::GazeMode && !r.on));
    cp.gaze_only_selected = false;
    cp.controls[static_cast<std::size_t>(wiper)].config = {};

    // Scrolling stays within the list; layout fits and doesn't overlap.
    list.filter = ListFilter::All;
    scroll_list(list, cp, -5);
    CHECK(list.scroll == 0);
    scroll_list(list, cp, 100000);
    CHECK(list.scroll == static_cast<int>(all.size()) - kListRows);
    items = control_list_page(cp, list, "abc");
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& a = items[i].rect;
        CHECK((a.l >= 0 && a.r <= kListWidth && a.t >= 0 && a.b <= list_window_height()));
        if (!items[i].clickable()) continue;
        for (std::size_t j = i + 1; j < items.size(); ++j)
            if (items[j].clickable()) {
                const auto& o = items[j].rect;
                CHECK_FALSE((a.l < o.r && o.l < a.r && a.t < o.b && o.t < a.b));
            }
    }
    const auto up = std::find_if(items.begin(), items.end(), [](const UiItem& it) {
        return it.kind == UiItem::Kind::Run && it.group == static_cast<int>(ListAction::PageUp);
    });
    click_list(list, cp, *up);
    CHECK(list.scroll == static_cast<int>(all.size()) - 2 * kListRows);
    const auto tab = std::find_if(items.begin(), items.end(), [](const UiItem& it) { return it.kind == UiItem::Kind::Tab && it.group == 1; });
    click_list(list, cp, *tab);
    CHECK(list.filter == ListFilter::Visible);
    CHECK(list.scroll == 0);
}

TEST_CASE("control list: gaze and hands of all shown controls" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf", model));
    const Settings s;
    Cockpit cp = build_cockpit(model, zero_value, s);
    ControlList list;
    auto button = [&](ListAction a, int row = -1) {
        const auto items = control_list_page(cp, list, "");
        return *std::find_if(items.begin(), items.end(), [&](const UiItem& it) {
            return it.kind == UiItem::Kind::Run && it.group == static_cast<int>(a) && (row < 0 || it.row == row);
        });
    };
    auto apply = [&](const ListClick& r, TargetedBy by) {
        std::vector<ProfileEntry> entries;
        for (int c : r.controls) {
            ProfileEntry e = control_entry(cp, c);
            set_responds(e.config, cp.gaze_only_selected, by, r.on);
            cp.controls[static_cast<std::size_t>(c)].config = e.config;
            entries.push_back(e);
        }
        return entries;
    };
    // A search showing 2 controls: one click, both change; the next click switches them on again.
    list.search = "wiper";
    CHECK(button(ListAction::GazeAll).text == "gaze 2/2");
    ListClick r = click_list(list, cp, button(ListAction::GazeAll));
    CHECK((r.action == ListAction::GazeAll && !r.on));
    REQUIRE(r.controls.size() == 2);
    const auto entries = apply(r, TargetedBy::Gaze);
    CHECK(button(ListAction::GazeAll).text == "gaze 0/2");
    CHECK(button(ListAction::HandsAll).text == "hands 2/2");
    r = click_list(list, cp, button(ListAction::GazeAll));
    CHECK((r.on && r.controls.size() == 2));

    // Batch save: one pass, both entries written.
    const std::string text = upsert_profile_entries("", entries, "about");
    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(text, p, w));
    CHECK(p.entries.size() == 2);

    // Many controls: the first click arms (button text says what happens), the second one acts.
    list.search.clear();
    r = click_list(list, cp, button(ListAction::GazeAll));
    CHECK(r.action == ListAction::None);
    CHECK(list.armed == static_cast<int>(ListAction::GazeAll));
    CHECK(button(ListAction::GazeAll).text == "all on? 2"); // some are off: all on first
    r = click_list(list, cp, button(ListAction::GazeAll));
    CHECK((r.action == ListAction::GazeAll && r.on && r.controls.size() == 2));
    apply(r, TargetedBy::Gaze);
    click_list(list, cp, button(ListAction::GazeAll));
    r = click_list(list, cp, button(ListAction::GazeAll));
    CHECK((!r.on && r.controls.size() == cp.controls.size()));

    // Any other click disarms.
    click_list(list, cp, button(ListAction::HandsAll));
    CHECK(list.armed != 0);
    click_list(list, cp, button(ListAction::Down));
    CHECK(list.armed == 0);

    // "Only selected": a whole group is selected with one button.
    cp.gaze_only_selected = true;
    list.filter = ListFilter::Groups;
    list.scroll = 0;
    REQUIRE_FALSE(cp.groups.empty());
    int g = -1;
    for (const ListRow& row : list_rows(cp, list))
        if (g < 0 && cp.groups[static_cast<std::size_t>(row.group)].controls.size() <= 20) g = row.group;
    REQUIRE(g >= 0);
    UiItem it{UiItem::Kind::Run, {}, "", g};
    it.group = static_cast<int>(ListAction::GroupGazeAll);
    r = click_list(list, cp, it);
    CHECK((r.on && r.group == g && r.controls.size() == cp.groups[static_cast<std::size_t>(g)].controls.size()));
}

TEST_CASE("added controls: profile, gaze target, bindings, editor (C172)" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf", model));
    const Settings s;
    const Cockpit plain = build_cockpit(model, zero_value, s);
    // A spot on the panel: where a ray from the pilot eye, forward and a bit down, meets the scene.
    const Ray ray{plain.pilot_eye, normalize(Vec3{0.1, -0.35, -1})};
    const auto h = plain.scene.raycast(ray);
    REQUIRE(h);
    const Vec3 at = ray.origin + ray.dir * h->t;

    const std::string text = std::format(R"({{"controls": [
        {{"label": "My button", "add": {{"at": [{}, {}, {}]}}, "push": {{"command": "sim/lights/landing_lights_toggle"}}}},
        {{"add": {{"at": [0, 0, 0]}}}},
        {{"label": "bad", "add": {{"at": [1, 2]}}}}]}})",
                                         at.x, at.y, at.z);
    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(text, p, w));
    CHECK(w.size() == 2); // no label; bad "at"
    REQUIRE(p.entries.size() == 1);
    CHECK(p.entries[0].match == kAddedMatch);

    const Cockpit cp = build_cockpit(model, zero_value, s, &p);
    REQUIRE(cp.controls.size() == plain.controls.size() + 1);
    const int ci = static_cast<int>(cp.controls.size()) - 1;
    const Control& c = cp.controls.back();
    CHECK(c.label == "My button");
    REQUIRE(c.added);
    CHECK(c.bounds.radius == doctest::Approx(s.added_control_radius_m));
    CHECK(cp.warnings.empty() == plain.warnings.empty()); // "selects no control" is not reported

    // Gaze: looking at the spot picks the added control.
    TargetResolver r(cp, s);
    CHECK(r.resolve(ray).control == ci);

    // Inputs: only the bound ones do something.
    const auto push = plan_button(c, model, Button::Push, true, zero_value);
    REQUIRE(push.size() == 1);
    CHECK(push[0].kind == Action::Kind::CommandBegin);
    CHECK(push[0].command == "sim/lights/landing_lights_toggle");
    CHECK(plan_button(c, model, Button::Pull, true, zero_value).empty());
    CHECK(plan_input(c, model, Channel::Primary, Input::Cw, ConcentricPrimary::Outer, -1, zero_value).empty());

    // Highlight: the sphere, no animation; not in the template.
    const auto hg = highlight_groups(cp, model, static_cast<std::size_t>(ci), 1.1, 0.002);
    REQUIRE(hg.size() == 1);
    CHECK(hg[0].chain.empty());
    CHECK(profile_template(cp, model, "x.acf").find("My button") == std::string::npos);

    // Profile round trip: written with "add", no "match"; upsert keeps one entry, even with a default config.
    ProfileEntry e = control_entry(cp, ci);
    REQUIRE(e.add);
    e.config = ControlConfig{};
    std::string t = upsert_profile_entry(text, e, "about");
    CHECK(t.find("\"match\": \"added\"") == std::string::npos);
    Profile p2;
    REQUIRE(parse_profile(t, p2, w));
    REQUIRE(p2.entries.size() == 1);
    CHECK(p2.entries[0].add);
    CHECK(p2.entries[0].config.inputs[4].kind == InputBinding::Kind::Default);
    const auto removed = remove_profile_entry(t, "My button", std::string(kAddedMatch), "");
    REQUIRE(removed);
    Profile p3;
    REQUIRE(parse_profile(*removed, p3, w));
    CHECK(p3.entries.empty());

    // Editor: rename button; "delete control" leaves the config alone and asks the plugin.
    ControlEditor ed = open_editor(cp, model, ci);
    REQUIRE(ed.add);
    const auto items = editor_page(ed, s, -1);
    auto run = [&](EditorAction a) {
        return std::find_if(items.begin(), items.end(), [&](const UiItem& it) {
            return it.kind == UiItem::Kind::Run && it.group == static_cast<int>(a);
        });
    };
    REQUIRE(run(EditorAction::Rename) != items.end());
    REQUIRE(run(EditorAction::Remove) != items.end());
    CHECK(run(EditorAction::Remove)->text == "delete control");
    const ControlConfig before = ed.config;
    const EditorClick del = click_editor(ed, s, *run(EditorAction::Remove));
    CHECK(del.action == EditorAction::Remove);
    CHECK_FALSE(del.changed);
    CHECK(ed.config.inputs[4].kind == before.inputs[4].kind);
    CHECK(click_editor(ed, s, *run(EditorAction::Rename)).action == EditorAction::Rename);
}
