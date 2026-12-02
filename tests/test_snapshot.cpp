// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Diagnostics snapshot (core/snapshot.h): written by vrknob/snapshot, read by obj8dump --snapshot.

#include "vrknob/snapshot.h"

#include <doctest/doctest.h>

using namespace vrknob;

TEST_CASE("snapshot: round trip, lenient parsing, values") {
    Snapshot s;
    s.version = "1.0.0 (abc1234-dirty)";
    s.acf = "C:/X-Plane 12/Aircraft/My Plane/a321.acf"; // spaces in the path
    s.head = std::array<double, 5>{-0.21, 0.39, 0.07, 359.9, -28.5};
    s.values["anim/oldIrs/rem"] = 1;
    s.values["AirbusFBW/ACP1KnobPush[11]"] = 0.25;
    s.missing = {"1-sim/vrManipsVisible"};
    std::vector<std::string> w;
    const Snapshot r = parse_snapshot(snapshot_text(s), w);
    CHECK(w.empty());
    CHECK(r.version == s.version);
    CHECK(r.acf == s.acf);
    REQUIRE(r.head);
    CHECK((*r.head)[3] == doctest::Approx(359.9));
    CHECK_FALSE(r.gaze);
    CHECK(r.values == s.values);
    CHECK(r.missing == s.missing);

    const ValueFn v = snapshot_values(r);
    CHECK(v(DataRef::parse("anim/oldIrs/rem")) == 1.0);
    CHECK(v(DataRef::parse("AirbusFBW/ACP1KnobPush[11]")) == 0.25);
    CHECK(v(DataRef::parse("not/in/snapshot")) == 0.0);

    const Snapshot bad = parse_snapshot("value x\r\nhead 1 2 3\nfoo bar\n# comment\nvalue a/b 2\n", w);
    CHECK(w.size() == 3);
    CHECK(bad.values.at("a/b") == 2.0);
    CHECK_FALSE(bad.head);

    // Eye tracking: the gaze direction goes along.
    s.gaze = std::array<double, 2>{12.5, -31.25};
    const Snapshot e = parse_snapshot(snapshot_text(s), w);
    REQUIRE(e.gaze);
    CHECK((*e.gaze)[0] == doctest::Approx(12.5));
    CHECK((*e.gaze)[1] == doctest::Approx(-31.25));
}
