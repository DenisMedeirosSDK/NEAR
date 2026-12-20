#include "core/hash.h"
#include "core/id.h"

#include <doctest/doctest.h>

#include <string>

using namespace nr::literals;

TEST_CASE("id: same name gives the same id, at compile time and at run time") {
    constexpr nr::NameId kJump = "jump"_id;
    static_assert(kJump == nr::NameId("jump"));
    static_assert(kJump != "jumps"_id);
    const std::string runtime = "jump";
    CHECK(nr::NameId(runtime) == kJump);
    CHECK_FALSE(nr::NameId().valid());
}

TEST_CASE("hash: values are fixed, so saved hashes stay valid") {
    // Known values: if these change, every stored state and asset hash breaks.
    CHECK(nr::fnv1a("") == 14695981039346656037ull);
    CHECK(nr::fnv1a("a") == 0xaf63dc4c8601ec8cull);
    CHECK(nr::hash_string("") == 0x2d06800538d394c2ull);
    CHECK(nr::hash_string("near") != nr::hash_string("near", 1));
}
