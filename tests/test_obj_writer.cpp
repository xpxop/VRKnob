#include "vrknob/obj8.h"
#include "vrknob/obj_writer.h"

#include <doctest/doctest.h>

using namespace vrknob;

TEST_CASE("generated OBJ8 parses back with our own parser") {
    const auto tris = make_reticle(0.01, 0.003, 0.001);
    CHECK(tris.size() == 10);
    const std::string text = make_obj8(tris, "palette.png", Palette::kGreen);
    Obj8 obj;
    auto err = parse_obj8(text, obj);
    REQUIRE_MESSAGE(!err, (err ? err->message : ""));
    CHECK(obj.vertices.size() == 30);
    CHECK(obj.indices.size() == 30);
    REQUIRE(obj.batches.size() == 1);
    CHECK(obj.batches[0].count == 30);
    CHECK(obj.vertices[0].z == doctest::Approx(0));
}

TEST_CASE("inflate grows geometry away from the centre") {
    const std::vector<Triangle> t{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    const auto big = inflate(t, {0, 0, 0}, 2.0, 0.5);
    CHECK(big[0].a.x == doctest::Approx(2.5));
    CHECK(big[0].b.y == doctest::Approx(2.5));
}

TEST_CASE("PNG encoder produces a well-formed file") {
    const auto png = Palette::png();
    REQUIRE(png.size() > 57);
    CHECK(png[0] == 0x89);
    CHECK(png[1] == 'P');
    // IEND chunk: length 0, "IEND", CRC AE 42 60 82.
    const std::size_t e = png.size() - 12;
    CHECK(png[e + 4] == 'I');
    CHECK(png[e + 7] == 'D');
    CHECK(png[png.size() - 4] == 0xAE);
    CHECK(png[png.size() - 1] == 0x82);
}
