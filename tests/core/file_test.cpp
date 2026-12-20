#include "core/file.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

TEST_CASE("file: text round trip through a path with accents") {
    const TempDir temp;
    const auto path = (temp / "") / nr::path_from_utf8("pasta ação/cena é.json");
    REQUIRE(nr::write_text_atomic(path, "{\"ok\": true}\n"));
    const auto text = nr::read_text(path);
    REQUIRE(text);
    CHECK(*text == "{\"ok\": true}\n");
    CHECK(nr::path_to_utf8(path).ends_with("pasta ação/cena é.json"));
}

TEST_CASE("file: replacing leaves no temporary file behind") {
    const TempDir temp;
    const auto path = temp / "a.txt";
    REQUIRE(nr::write_text_atomic(path, "first"));
    REQUIRE(nr::write_text_atomic(path, "second"));
    CHECK(*nr::read_text(path) == "second");
    CHECK_FALSE(std::filesystem::exists(temp / "a.txt.tmp"));
}

TEST_CASE("file: missing file explains itself") {
    const TempDir temp;
    const auto result = nr::read_bytes(temp / "missing.bin");
    REQUIRE_FALSE(result);
    CHECK(result.error().message.contains("missing.bin' does not exist"));
}
