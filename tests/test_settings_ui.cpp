// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Settings window model (M5a): rows, value changes, layout and saving.

#include "vrknob/settings_io.h"
#include "vrknob/settings_ui.h"
#include "vrknob/xr_bridge.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <sstream>

using namespace vrknob;

namespace {

const SettingRow& row(std::string_view key) {
    for (const auto& r : setting_rows())
        if (r.key == key) return r;
    FAIL("no row " << key);
    return setting_rows()[0];
}

int row_index(std::string_view key) {
    const auto& rows = setting_rows();
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (rows[i].key == key) return static_cast<int>(i);
    return -1;
}

std::vector<std::string> top_level_keys(const std::string& json) {
    std::vector<std::string> keys;
    std::istringstream in(json);
    std::string line;
    while (std::getline(in, line))
        if (line.starts_with("  \"")) keys.push_back(line.substr(3, line.find('"', 3) - 3));
    return keys;
}

} // namespace

TEST_CASE("settings ui: every settings.json key has a row") {
    const auto keys = top_level_keys(settings_json(Settings{}));
    REQUIRE(keys.size() > 30);
    for (const auto& k : keys) {
        const bool covered = std::any_of(setting_rows().begin(), setting_rows().end(), [&](const SettingRow& r) {
            return r.key == k || r.key.starts_with(k + ".");
        });
        CHECK_MESSAGE(covered, k);
    }
    // Rows are well-formed.
    for (const auto& r : setting_rows()) {
        CHECK_MESSAGE(!r.help.empty(), r.key);
        if (r.kind == RowKind::Command) CHECK(!r.command.empty());
        else CHECK_MESSAGE((r.get && r.set), r.key);
        if (r.kind == RowKind::Number) {
            const double d = r.get(Settings{});
            CHECK_MESSAGE((d >= r.min && d <= r.max), r.key);
        }
    }
    CHECK(setting_groups().size() == 10); // Targeting, Gaze, Display, Highlight, VR, Left/Right hand, Vive, Encoder, Axis
}

TEST_CASE("settings ui: adjusting values") {
    Settings s;
    const auto& t = row("lock_timeout_s");
    adjust_row(s, t, +1);
    CHECK(s.lock_timeout_s == doctest::Approx(1.6));
    CHECK(row_value_text(s, t) == "1.6");
    CHECK_FALSE(row_is_default(s, t));
    for (int i = 0; i < 200; ++i) adjust_row(s, t, +1);
    CHECK(s.lock_timeout_s == doctest::Approx(10.0)); // clamped
    reset_row(s, t);
    CHECK(s.lock_timeout_s == 1.5);
    CHECK(row_is_default(s, t));

    // Snapping: an off-grid value lands on the grid.
    s.cone_deg = 2.1;
    adjust_row(s, row("cone_deg"), +1);
    CHECK(s.cone_deg == doctest::Approx(2.25));

    adjust_row(s, row("moving_parts_occlude"), +1);
    CHECK(s.moving_parts_occlude);
    CHECK(row_value_text(s, row("moving_parts_occlude")) == "on");

    const auto& style = row("highlight_style");
    adjust_row(s, style, -1); // wraps: ring -> shell
    CHECK(s.look.style == HighlightStyle::Shell);
    CHECK(row_value_text(s, style) == "shell");
    adjust_row(s, style, +1);
    CHECK(s.look.style == HighlightStyle::Ring);

    // Encoder preset sets the preset's values.
    adjust_row(s, row("encoder_preset"), +1);
    CHECK(s.encoder_preset == EncoderPreset::TcaBoeing);
    CHECK(s.bounce_max_s == doctest::Approx(0.15));
    reset_row(s, row("encoder_preset"));
    CHECK(s.bounce_max_s == 0.0);

    // Colours cycle through presets and keep their alpha; alpha is its own row.
    const auto& fc = row("focus_color");
    CHECK(row_value_text(s, fc) == "light blue");
    adjust_row(s, fc, +1);
    CHECK(row_value_text(s, fc) == "pale blue");
    CHECK(s.look.focus_color.a == doctest::Approx(0.15f));
    adjust_row(s, row("focus_color.a"), +1);
    CHECK(s.look.focus_color.a == doctest::Approx(0.20f));
    s.look.focus_color = {0.1f, 0.2f, 0.3f, 0.5f};
    CHECK(row_value_text(s, fc) == "custom");
    adjust_row(s, fc, +1);
    CHECK(row_value_text(s, fc) == "light blue");

    // Axis sub-values.
    const auto& idx = row("axis_turn.index");
    CHECK(row_value_text(s, idx) == "off");
    adjust_row(s, idx, +1);
    CHECK(s.axis_turn.index == 0);
    adjust_row(s, row("axis_turn2.invert"), +1);
    CHECK(s.axis_turn2.invert);
    adjust_row(s, row("axis_turn.expo"), +1);
    CHECK(s.axis_turn.expo == doctest::Approx(0.1));
}

TEST_CASE("settings ui: page layout and clicks") {
    Settings s;
    const int h = settings_window_height();
    for (std::size_t g = 0; g < setting_groups().size(); ++g) {
        const auto items = settings_page(s, static_cast<int>(g), -1);
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& r = items[i].rect;
            CHECK((r.l >= 0 && r.r <= kSettingsWidth && r.t >= 0 && r.b <= h && r.l < r.r && r.t < r.b));
            if (!items[i].clickable()) continue;
            for (std::size_t j = i + 1; j < items.size(); ++j) {
                if (!items[j].clickable()) continue;
                const auto& o = items[j].rect;
                CHECK_FALSE((r.l < o.r && o.l < r.r && r.t < o.b && o.t < r.b)); // no overlaps
            }
        }
        CHECK(std::count_if(items.begin(), items.end(), [](const UiItem& it) { return it.kind == UiItem::Kind::Tab; }) ==
              static_cast<long>(setting_groups().size()));
        CHECK(items.back().kind == UiItem::Kind::Help);
    }

    // Gaze page: "+" on the scene radius needs a rebuild; the lock timeout doesn't.
    const int gaze = static_cast<int>(std::find(setting_groups().begin(), setting_groups().end(), "Gaze") -
                                      setting_groups().begin());
    auto items = settings_page(s, gaze, row_index("scene_radius_m"));
    CHECK(items.back().text == row("scene_radius_m").help);
    const auto plus = std::find_if(items.begin(), items.end(), [](const UiItem& it) {
        return it.kind == UiItem::Kind::Plus && it.row == row_index("scene_radius_m");
    });
    REQUIRE(plus != items.end());
    const int hit = hit_item(items, (plus->rect.l + plus->rect.r) / 2, (plus->rect.t + plus->rect.b) / 2);
    REQUIRE(hit == static_cast<int>(plus - items.begin()));
    ClickResult res = click_item(s, items[static_cast<std::size_t>(hit)]);
    CHECK(res.changed);
    CHECK(res.rebuild);
    CHECK(res.key == "scene_radius_m");
    CHECK(s.scene_radius_m == doctest::Approx(2.75));
    CHECK(hit_item(items, 1, 1) == -1);

    // At the limit nothing changes.
    s.lock_timeout_s = 10;
    UiItem p{UiItem::Kind::Plus, {}, "+", row_index("lock_timeout_s")};
    res = click_item(s, p);
    CHECK_FALSE(res.changed);
    s.lock_timeout_s = 1.5;
    res = click_item(s, p);
    CHECK(res.changed);
    CHECK_FALSE(res.rebuild);

    // Tabs switch pages; learn buttons run their command.
    items = settings_page(s, 0, -1);
    CHECK(click_item(s, items[2]).group == 2);
    const int axis = static_cast<int>(setting_groups().size()) - 1;
    items = settings_page(s, axis, -1);
    const auto run = std::find_if(items.begin(), items.end(), [](const UiItem& it) { return it.kind == UiItem::Kind::Run; });
    REQUIRE(run != items.end());
    CHECK(click_item(s, *run).command == "vrknob/axis_learn_turn");
}

TEST_CASE("settings ui: saving keeps foreign keys") {
    Settings s;
    s.lock_timeout_s = 2.5;
    s.axis_turn.index = 26;
    const std::string old = "{ // my settings\n \"_comment\": \"mine\", \"lock_timeout_s\": 1.0, \"something\": 3 }";
    const std::string text = merge_settings_text(old, s);
    CHECK(text.find("\"_comment\": \"mine\"") != std::string::npos);
    CHECK(text.find("\"something\": 3") != std::string::npos);
    Settings back;
    std::vector<std::string> w;
    REQUIRE(parse_settings(text, back, w));
    CHECK(back.lock_timeout_s == 2.5);
    CHECK(back.axis_turn.index == 26);
    CHECK(w.size() == 1); // "something" is unknown
    CHECK(merge_settings_text("not json", s) == settings_json(s));
}

TEST_CASE("settings: renamed controller button keys (1.1.0 names) still load") {
    Settings s;
    std::vector<std::string> w;
    REQUIRE(parse_settings(R"({"xr_left_y": "none", "xr_right_a": "push_right", "xr_right_b": "swap",
                               "xr_right_upper": "pull"})",
                           s, w));
    CHECK(w.empty());
    CHECK(s.xr_left_upper == HandButton::None);
    CHECK(s.xr_right_lower == HandButton::PushRight);
    CHECK(s.xr_right_upper == HandButton::Pull); // the new key wins over the old one
    const std::string text = merge_settings_text(R"({"xr_left_y": "none"})", s);
    CHECK(text.find("xr_left_y") == std::string::npos);
    CHECK(text.find("\"xr_left_upper\": \"none\"") != std::string::npos);
}

TEST_CASE("settings ui: hand pages name the detected controller's buttons") {
    const auto& rows = setting_rows();
    auto row = [&](const char* key) -> const SettingRow& {
        const auto it = std::find_if(rows.begin(), rows.end(), [&](const SettingRow& r) { return r.key == key; });
        REQUIRE(it != rows.end());
        return *it;
    };
    SettingsContext ctx;
    CHECK(row_label(row("xr_right_upper"), ctx) == "  Upper button"); // no controller yet
    ctx.controller[1] = kXrKindTouch;
    ctx.controller[0] = kXrKindVive;
    CHECK(row_label(row("xr_right_upper"), ctx) == "  Upper button (B)");
    CHECK(row_label(row("xr_right_buttons"), ctx) == "Controller buttons (Touch)");
    CHECK(row_label(row("xr_left_upper"), ctx) == "  Upper button (Vive: see Vive tab)");
    CHECK(row_label(row("xr_left_trigger"), ctx) == "  Trigger (trigger)");
    CHECK(row_label(row("xr_vive_menu"), ctx) == "Menu button");
}

TEST_CASE("settings ui: only cockpit settings rebuild the cockpit") {
    for (const auto& r : setting_rows()) {
        CAPTURE(r.key);
        if (r.cockpit) CHECK(r.rebuild);
    }
    for (const char* k : {"scene_radius_m", "moving_parts_occlude", "max_control_radius_m", "added_control_radius_m",
                          "concentric_primary"})
        CHECK(row(k).cockpit);
    for (const char* k : {"highlight_style", "focus_color", "focus_color.a", "gaze_look.style", "gaze_highlight_own",
                          "highlight", "cross_color", "highlight_blend", "ring_size", "flashlight"}) {
        CAPTURE(k);
        CHECK(row(k).rebuild);
        CHECK_FALSE(row(k).cockpit);
    }
    Settings s;
    UiItem plus{UiItem::Kind::Plus, {}, "+", row_index("scene_radius_m")};
    const ClickResult res = click_item(s, plus);
    CHECK(res.rebuild);
    CHECK(res.cockpit);
    UiItem style{UiItem::Kind::Plus, {}, ">", row_index("highlight_style")};
    const ClickResult res2 = click_item(s, style);
    CHECK(res2.rebuild);
    CHECK_FALSE(res2.cockpit);
}

TEST_CASE("settings ui: highlight page edits the global look or a source's own look") {
    Settings s;
    const int page = static_cast<int>(std::find(setting_groups().begin(), setting_groups().end(), "Highlight") -
                                      setting_groups().begin());
    REQUIRE(page < static_cast<int>(setting_groups().size()));
    auto shown = [&](std::string_view key) {
        const auto items = settings_page(s, page, -1);
        return std::any_of(items.begin(), items.end(), [&](const UiItem& it) { return it.row == row_index(key); });
    };
    // Global, ring: ring rows, no light / mesh rows; no own-look switch.
    CHECK(shown("highlight_style"));
    CHECK(shown("ring_width_mm"));
    CHECK_FALSE(shown("light_size"));
    CHECK_FALSE(shown("mesh_period_m"));
    CHECK_FALSE(shown("gaze_highlight_own"));
    CHECK_FALSE(shown("gaze_look.style"));
    CHECK_FALSE(shown("highlight_blend")); // no effect in XP12: only while set to glass
    s.highlight_blend = HighlightBlend::Glass;
    CHECK(shown("highlight_blend"));
    s.highlight_blend = HighlightBlend::Plain;
    // The rows follow the style.
    s.look.style = HighlightStyle::Halo;
    CHECK(shown("light_size"));
    CHECK(shown("halo_dots"));
    CHECK_FALSE(shown("ring_width_mm"));
    CHECK_FALSE(shown("glow")); // lights: no glow switch
    CHECK(shown("flashlight"));
    s.look.style = HighlightStyle::DottedShell;
    CHECK(shown("dot_size_mm"));
    CHECK_FALSE(shown("light_dot_size"));
    CHECK_FALSE(shown("ring_size"));
    s.look.style = HighlightStyle::Shell;
    CHECK(shown("glow"));
    // Greyed out (shown, no buttons) while the switch / size mode doesn't use them.
    auto buttons = [&](std::string_view key) {
        const auto items = settings_page(s, page, -1);
        return std::count_if(items.begin(), items.end(), [&](const UiItem& it) { return it.row == row_index(key) && it.clickable(); });
    };
    auto greyed = [&](std::string_view key) {
        const auto items = settings_page(s, page, -1);
        return std::any_of(items.begin(), items.end(), [&](const UiItem& it) { return it.row == row_index(key) && it.disabled; });
    };
    CHECK(greyed("glow_luminance"));
    CHECK(buttons("glow_luminance") == 0);
    CHECK(greyed("flashlight_size"));
    s.look.glow = true;
    CHECK_FALSE(greyed("glow_luminance"));
    CHECK(buttons("glow_luminance") == 3);
    s.look.style = HighlightStyle::Ring;
    CHECK_FALSE(greyed("ring_gap"));
    CHECK(greyed("ring_diameter_mm"));
    s.look.ring_size = RingSize::Absolute;
    CHECK(greyed("ring_gap"));
    CHECK(greyed("ring_gap_min_mm"));
    CHECK_FALSE(greyed("ring_diameter_mm"));
    s.look = HighlightLook{};
    s.look.style = HighlightStyle::Ring;
    s.look.ring_width_mm = 3;

    // The gaze: only the own-look switch until it is on; switching it on copies the global look.
    adjust_row(s, row("highlight_edit"), +1);
    CHECK(s.highlight_edit == 1);
    CHECK(shown("gaze_highlight_own"));
    CHECK_FALSE(shown("highlight_style"));
    CHECK_FALSE(shown("gaze_look.style"));
    UiItem on{UiItem::Kind::Plus, {}, "switch", row_index("gaze_highlight_own")};
    const ClickResult res = click_item(s, on);
    CHECK(res.changed);
    CHECK(res.rebuild);
    CHECK(s.gaze_highlight_own);
    CHECK(s.gaze_look.ring_width_mm == doctest::Approx(3.0));
    CHECK(shown("gaze_look.style"));
    CHECK(shown("gaze_look.ring_width_mm"));
    adjust_row(s, row("gaze_look.ring_width_mm"), +1);
    CHECK(s.gaze_look.ring_width_mm == doctest::Approx(3.1));
    CHECK(s.look.ring_width_mm == doctest::Approx(3.0)); // the global look is untouched
    CHECK(source_look(s, 0).ring_width_mm == doctest::Approx(3.1));
    CHECK(source_look(s, 1).ring_width_mm == doctest::Approx(3.0));
    // The page fits the window in every state.
    for (int e = 0; e < 4; ++e) {
        s.highlight_edit = e;
        for (const auto& it : settings_page(s, page, -1)) CHECK(it.rect.b <= settings_window_height());
    }
}
