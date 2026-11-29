// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Control groups (core/groups.h): automatic grouping, renames, overrides, list view, editor row.

#include "vrknob/cockpit.h"
#include "vrknob/control_editor.h"
#include "vrknob/groups.h"
#include "vrknob/profile.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <set>

using namespace vrknob;

namespace {

const ControlGroup* find_group(const Cockpit& cp, std::string_view title) {
    for (const auto& g : cp.groups)
        if (g.title() == title) return &g;
    return nullptr;
}

void check_partition(const Cockpit& cp) {
    std::vector<int> seen(cp.controls.size(), 0);
    std::set<std::string> titles;
    for (std::size_t gi = 0; gi < cp.groups.size(); ++gi) {
        const auto& g = cp.groups[gi];
        CHECK_FALSE(g.controls.empty());
        CHECK_MESSAGE(titles.insert(g.title()).second, g.title()); // unique
        for (int c : g.controls) {
            ++seen[static_cast<std::size_t>(c)];
            CHECK(cp.control_group[static_cast<std::size_t>(c)] == static_cast<int>(gi));
        }
    }
    for (std::size_t c = 0; c < seen.size(); ++c) CHECK_MESSAGE(seen[c] == 1, cp.controls[c].label);
}

} // namespace

TEST_CASE("groups: C172 instruments and radios" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/Cessna 172 SP/Cessna_172SP.acf", model));
    const Cockpit cp = build_cockpit(model, zero_value, Settings{});
    check_partition(cp);
    const auto* gns1 = find_group(cp, "Main panel | F/O | G430N1");
    REQUIRE(gns1);
    CHECK(gns1->controls.size() >= 15);
    CHECK(find_group(cp, "Main panel | F/O | G430N2"));
    CHECK(find_group(cp, "Main panel | Centre | Transponder Code"));
}

TEST_CASE("groups: Zibo 737 panels, renames and overrides" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf", model));
    const Settings s;
    Cockpit cp = build_cockpit(model, zero_value, s);
    check_partition(cp);
    const auto* fmc1 = find_group(cp, "Pedestal | Captain | FMC1");
    const auto* fmc2 = find_group(cp, "Pedestal | F/O | FMC2");
    REQUIRE(fmc1);
    REQUIRE(fmc2);
    CHECK(fmc1->controls.size() >= 60);
    CHECK(fmc2->controls.size() >= 60);
    CHECK(find_group(cp, "Glareshield | Captain | CAPT EFIS"));
    CHECK(find_group(cp, "Glareshield | F/O | FO EFIS"));
    const auto* mcp = find_group(cp, "Glareshield | Centre | Autopilot");
    REQUIRE(mcp);
    CHECK(mcp->controls.size() >= 20);
    CHECK(find_group(cp, "Overhead | Centre | IRS Keypad"));

    // Rename (by automatic title): area and side stay.
    apply_groups(cp, {{"Pedestal | Captain | FMC1", "CDU left"}});
    const auto* cdu = find_group(cp, "Pedestal | Captain | CDU left");
    REQUIRE(cdu);
    CHECK(cdu->auto_title == "Pedestal | Captain | FMC1");
    CHECK_FALSE(find_group(cp, "Pedestal | Captain | FMC1"));
    check_partition(cp);

    // Move one control into another group (by automatic title), and into a new group (by name).
    const int c0 = cdu->controls.front();
    cp.controls[static_cast<std::size_t>(c0)].config.group = "Pedestal | F/O | FMC2";
    apply_groups(cp, cp.group_names);
    CHECK(cp.groups[static_cast<std::size_t>(cp.control_group[static_cast<std::size_t>(c0)])].title() ==
          "Pedestal | F/O | FMC2");
    cp.controls[static_cast<std::size_t>(c0)].config.group = "My keys";
    apply_groups(cp, cp.group_names);
    CHECK(cp.groups[static_cast<std::size_t>(cp.control_group[static_cast<std::size_t>(c0)])].title() ==
          "Pedestal | Captain | My keys");
    check_partition(cp);

    // The profile carries both: "group" per control, "group_names" at the root.
    std::string text = set_group_name("", "Pedestal | Captain | FMC1", "CDU left", "about");
    ProfileEntry e = control_entry(cp, c0);
    text = upsert_profile_entry(text, e, "about");
    Profile p;
    std::vector<std::string> w;
    REQUIRE(parse_profile(text, p, w));
    CHECK(w.empty());
    CHECK(p.group_names.at("Pedestal | Captain | FMC1") == "CDU left");
    const Cockpit cp2 = build_cockpit(model, zero_value, s, &p);
    CHECK(find_group(cp2, "Pedestal | Captain | CDU left"));
    CHECK(cp2.groups[static_cast<std::size_t>(cp2.control_group[static_cast<std::size_t>(c0)])].name == "My keys");
    CHECK(set_group_name(text, "Pedestal | Captain | FMC1", "", "about").find("group_names") == std::string::npos);
}

TEST_CASE("groups: list view and editor row" *
          doctest::skip(!std::filesystem::exists(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf"))) {
    AircraftModel model;
    REQUIRE_FALSE(load_aircraft(VRKNOB_XP12_FILES_DIR "/B737-800X/b738_4k.acf", model));
    const Settings s;
    Cockpit cp = build_cockpit(model, zero_value, s);
    ControlList list;
    list.filter = ListFilter::Groups;
    auto rows = list_rows(cp, list);
    CHECK(rows.size() == cp.groups.size()); // all collapsed: headers only
    auto items = control_list_page(cp, list, "");
    auto find = [&](ListAction a, int row) {
        return std::find_if(items.begin(), items.end(), [&](const UiItem& it) {
            return it.kind == UiItem::Kind::Run && it.group == static_cast<int>(a) && it.row == row;
        });
    };
    // Open the first group: its members follow the header.
    const auto open = find(ListAction::GroupToggle, 0);
    REQUIRE(open != items.end());
    CHECK(open->text == "open");
    click_list(list, cp, *open);
    rows = list_rows(cp, list);
    CHECK(rows.size() == cp.groups.size() + cp.groups[0].controls.size());
    CHECK(rows[1].control == cp.groups[0].controls[0]);
    // Layout of the groups view fits and doesn't overlap.
    items = control_list_page(cp, list, "");
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& a = items[i].rect;
        CHECK((a.l >= 0 && a.r <= kListWidth && a.b <= list_window_height()));
        if (!items[i].clickable()) continue;
        for (std::size_t j = i + 1; j < items.size(); ++j)
            if (items[j].clickable()) {
                const auto& o = items[j].rect;
                CHECK_FALSE((a.l < o.r && o.l < a.r && a.t < o.b && o.t < a.b));
            }
    }

    // A search shows only groups with matches, expanded.
    list.search = "efis";
    rows = list_rows(cp, list);
    std::set<int> groups;
    for (const auto& r : rows)
        if (r.control >= 0) groups.insert(r.group);
    CHECK(groups.size() >= 2);
    list.search.clear();

    // Group ignore all: FMC1 has > 20 controls, so the first click arms.
    int fmc1 = -1;
    for (std::size_t g = 0; g < cp.groups.size(); ++g)
        if (cp.groups[g].name == "FMC1") fmc1 = static_cast<int>(g);
    REQUIRE(fmc1 >= 0);
    list.expanded.clear();
    list.scroll = 0;
    while (true) { // scroll until the FMC1 header is on the page
        items = control_list_page(cp, list, "");
        if (find(ListAction::GroupIgnoreAll, fmc1) != items.end()) break;
        const int before = list.scroll;
        scroll_list(list, cp, kListRows);
        REQUIRE(list.scroll != before);
    }
    ListClick r = click_list(list, cp, *find(ListAction::GroupIgnoreAll, fmc1));
    CHECK(r.action == ListAction::None);
    items = control_list_page(cp, list, "");
    CHECK(find(ListAction::GroupIgnoreAll, fmc1)->text.starts_with("sure?"));
    r = click_list(list, cp, *find(ListAction::GroupIgnoreAll, fmc1));
    CHECK(r.action == ListAction::GroupIgnoreAll);
    CHECK(r.controls.size() == cp.groups[static_cast<std::size_t>(fmc1)].controls.size());
    r = click_list(list, cp, *find(ListAction::GroupRename, fmc1));
    CHECK(r.action == ListAction::GroupRename);
    CHECK(r.text == "FMC1");

    // Editor: the Group row cycles automatic -> groups -> automatic.
    const int c = cp.groups[static_cast<std::size_t>(fmc1)].controls.front();
    ControlEditor ed = open_editor(cp, model, c);
    CHECK(ed.auto_group_title == "Pedestal | Captain | FMC1");
    CHECK(ed.group_values.size() == cp.groups.size() + 1);
    ed.page = 1;
    auto eitems = editor_page(ed, s, -1);
    const auto plus = std::find_if(eitems.begin(), eitems.end(),
                                   [](const UiItem& it) { return it.kind == UiItem::Kind::Plus && it.row == 107; });
    REQUIRE(plus != eitems.end());
    CHECK(click_editor(ed, s, *plus).changed);
    REQUIRE(ed.config.group.has_value());
    CHECK(*ed.config.group == ed.group_values[1]);
    const auto reset = std::find_if(eitems.begin(), eitems.end(),
                                    [](const UiItem& it) { return it.kind == UiItem::Kind::Reset && it.row == 107; });
    click_editor(ed, s, *reset);
    CHECK_FALSE(ed.config.group.has_value());
}
