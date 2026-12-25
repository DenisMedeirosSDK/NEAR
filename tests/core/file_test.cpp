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

TEST_CASE("file: the closest folder with something in it is found from below") {
    const TempDir temp;
    REQUIRE(nr::write_text_atomic(temp / "assets/a.txt", ""));
    REQUIRE(nr::write_text_atomic(temp / "inside/assets/a.txt", ""));
    REQUIRE(nr::write_text_atomic(temp / "inside/build/bin/program", ""));
    CHECK(nr::find_upwards(temp / "inside/build/bin", "assets") == temp / "inside");
    CHECK(nr::find_upwards(temp / "inside", "assets") == temp / "inside");
    CHECK(nr::find_upwards(temp / "assets", "assets") == (temp / "assets").parent_path());
    CHECK(nr::find_upwards(temp / "inside", "surely not anywhere").empty());
    CHECK(nr::find_upwards({}, "assets").empty());
}

// What makes near_game open from any current folder.
TEST_CASE("file: a program finds the project it was built in") {
    CHECK(std::filesystem::exists(nr::program_folder()));
    const std::filesystem::path project = nr::find_upwards(nr::program_folder(), "assets/scenes");
    REQUIRE_FALSE(project.empty());
    CHECK(std::filesystem::equivalent(project, nr::path_from_utf8(NEAR_SOURCE_DIR)));
}
