// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/acf.h"
#include "vrknob/paths.h"

#include <doctest/doctest.h>

#include <filesystem>

using namespace vrknob;

TEST_CASE("ACF fixture: object list, pilot eye, CG") {
    auto text = read_text_file(VRKNOB_FIXTURES_DIR "/mini.acf");
    REQUIRE(text);
    Acf acf;
    REQUIRE_FALSE(parse_acf(*text, acf));
    CHECK(acf.version == 1200);
    REQUIRE(acf.objects.size() == 2);
    CHECK(acf.objects[0].file == "../Mini Cockpit.obj"); // spaces kept
    CHECK(acf.objects[0].flags == 6157);
    CHECK(acf.objects[1].file == "instruments\\gauge.OBJ");
    CHECK(acf.objects[1].hide_dataref.name == "sim/cockpit2/switches/custom_slider_on");
    CHECK(acf.objects[1].hide_dataref.index == 22);
    CHECK(acf.objects[1].psi == doctest::Approx(90));
    CHECK(acf.objects[1].offset_raw.y == doctest::Approx(1.5));
    REQUIRE(acf.pilot_eye_ft);
    CHECK(acf.pilot_eye_ft->z == doctest::Approx(3.5));
    CHECK(acf.cg_z_ft.value_or(0) == doctest::Approx(2.9));
    CHECK(acf.identity.studio == "Mini Studio"); // trimmed
    CHECK(acf.identity.author == "A. Author");
    CHECK(acf.identity.name == "Mini Plane (test)");
}

TEST_CASE("path helpers") {
    CHECK(normalize_separators("C:\\X-Plane 12/Aircraft\\a.acf") == "C:/X-Plane 12/Aircraft/a.acf");

    namespace fs = std::filesystem;
    const fs::path fixtures = VRKNOB_FIXTURES_DIR;
    // Exact, with "..", with backslashes and with wrong letter case.
    CHECK(resolve_path(fixtures, "mini.obj").has_value());
    CHECK(resolve_path(fixtures / "sub", "../mini.obj").has_value());
    CHECK(resolve_path(fixtures.parent_path(), "fixtures\\MINI.OBJ").has_value());
    CHECK_FALSE(resolve_path(fixtures, "does_not_exist.obj").has_value());
}
