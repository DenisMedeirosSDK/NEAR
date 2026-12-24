#include "core/file.h"
#include "game/present/changes.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <fstream>
#include <ostream>

using game::Change;

TEST_CASE("changes: each line is told once, and only when it is whole") {
    const TempDir dir;
    game::Changes changes(dir / "changes.txt");
    CHECK(changes.poll().empty()); // no file yet
    const auto add = [&](std::string_view text) {
        std::ofstream(dir / "changes.txt", std::ios::app | std::ios::binary) << text;
    };
    add("clear\nchanged materials/gold.json\nshader sc");
    std::vector<Change> told = changes.poll();
    REQUIRE(told.size() == 2);
    CHECK(told[0].kind == Change::Kind::Clear);
    CHECK(told[1].kind == Change::Kind::Asset);
    CHECK(told[1].what == "materials/gold.json");
    CHECK(changes.poll().empty());
    add("ene\nproblem a.png: not a picture\n");
    told = changes.poll();
    REQUIRE(told.size() == 2);
    CHECK(told[0].kind == Change::Kind::Shader);
    CHECK(told[0].what == "scene");
    CHECK(told[1].what == "a.png: not a picture");
}
