#include "data/binary.h"
#include "data/serialize.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

namespace test_data {

enum class Motion : uint8_t { Static, Dynamic, LinearCast };
NR_ENUM(Motion, Static, Dynamic, LinearCast)

struct Health {
    float current = 100.f;
    float max = 100.f;
};
NR_REFLECT(Health, current, max)

struct Body {
    std::string label = "body";
    nr::Vec3 position{0.f, 1.f, 0.f};
    nr::Quat rotation = nr::quat_from_xyzw(0.f, 0.f, 0.f, 1.f);
    Motion motion = Motion::Static;
    int32_t layer = 2;
    bool awake = true;
    Health health{50.f, 100.f}; // default differs from Health{}
    std::vector<int32_t> tags;
};
NR_REFLECT(Body, label, position, rotation, motion, layer, awake, health, tags)

} // namespace test_data

using test_data::Body;
using test_data::Health;
using test_data::Motion;

namespace {

std::string to_text(const Body& body, const Body* base) {
    return nr::json::write(nr::data::write(body, base));
}

} // namespace

TEST_CASE("serialize: struct round trip is exact and in declaration order") {
    Body body;
    body.label = "crate";
    body.position = {1.5f, -2.f, 0.1f};
    body.rotation = nr::quat_from_xyzw(0.f, 0.70710677f, 0.f, 0.70710677f);
    body.motion = Motion::LinearCast;
    body.tags = {3, 1};
    const std::string text = to_text(body, nullptr);
    CHECK(text == R"({
  "label": "crate",
  "position": [1.5, -2, 0.1],
  "rotation": [0, 0.70710677, 0, 0.70710677],
  "motion": "linear_cast",
  "layer": 2,
  "awake": true,
  "health": {
    "current": 50,
    "max": 100
  },
  "tags": [3, 1]
}
)");
    Body back;
    REQUIRE(nr::data::read_text(text, "body.json", back));
    CHECK(nr::data::equal(body, back));
    CHECK(to_text(back, nullptr) == text);
}

TEST_CASE("serialize: with a base, only the differences are written and read back") {
    const Body defaults;
    Body body;
    body.position.y = 4.f;
    body.health.current = 10.f;
    const std::string text = to_text(body, &defaults);
    CHECK(text == R"({
  "position": [0, 4, 0],
  "health": {
    "current": 10
  }
}
)");
    Body back;
    REQUIRE(nr::data::read_text(text, "body.json", back));
    CHECK(nr::data::equal(body, back));
    CHECK(to_text(defaults, &defaults) == "{}\n");
}

TEST_CASE("serialize: an unknown field names the file, the line and the accepted fields") {
    Health health;
    auto result = nr::data::read_text("{\n  \"current\": 5,\n  \"helth\": 3\n}", "scenes/arena.json", health);
    REQUIRE_FALSE(result);
    CHECK(result.error().to_string() ==
          "scenes/arena.json:3:3: unknown field 'helth' in Health; accepted: current, max");
}

TEST_CASE("serialize: wrong types and values say what is accepted") {
    Body body;
    auto wrong_type = nr::data::read_text(R"({"health": {"max": "full"}})", "b.json", body);
    REQUIRE_FALSE(wrong_type);
    CHECK(wrong_type.error().to_string() ==
          "b.json:1:20: expected a number, got a string\n  in Health.max\n  in Body.health");

    auto wrong_enum = nr::data::read_text(R"({"motion": "flying"})", "b.json", body);
    REQUIRE_FALSE(wrong_enum);
    CHECK(wrong_enum.error().to_string() ==
          "b.json:1:12: unknown Motion 'flying'; accepted: static, dynamic, linear_cast\n  in Body.motion");

    auto short_vector = nr::data::read_text(R"({"position": [1, 2]})", "b.json", body);
    REQUIRE_FALSE(short_vector);
    CHECK(short_vector.error().message == "b.json:1:14: expected an array of 3 numbers, got an array");

    auto out_of_range = nr::data::read_text(R"({"layer": 3000000000})", "b.json", body);
    REQUIRE_FALSE(out_of_range);
    CHECK(out_of_range.error().message ==
          "b.json:1:11: expected an integer from -2147483648 to 2147483647, got a number");
}

TEST_CASE("serialize: equal compares floats by bits") {
    CHECK(nr::data::equal(0.f, 0.f));
    CHECK_FALSE(nr::data::equal(0.f, -0.f));
    Health a;
    Health b;
    CHECK(nr::data::equal(a, b));
    b.max = 99.f;
    CHECK_FALSE(nr::data::equal(a, b));
}

// The undefined behavior sanitizer stops at a memcpy with a null pointer, even of nothing.
TEST_CASE("binary: nothing is read into an empty vector, also at the end of the bytes") {
    std::vector<uint32_t> none;
    nr::data::BinaryReader empty({});
    CHECK(empty.raw(none.data(), 0));
    CHECK_FALSE(empty.failed());
    uint32_t one = 7;
    CHECK_FALSE(empty.raw(&one, sizeof(one)));
    CHECK(one == 0);
    CHECK_FALSE(empty.raw(none.data(), 0)); // once failed, always failed
    CHECK(empty.failed());
}
