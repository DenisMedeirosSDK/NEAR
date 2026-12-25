#include "core/file.h"
#include "data/serialize.h"
#include "editor/document.h"
#include "game/sim/components.h"
#include "game/sim/schema.h"
#include "sim/components.h"
#include "support/cooked.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using nr::editor::Document;
using nr::json::Value;

constexpr std::string_view kScene = R"({
  "version": 1,
  "entities": {
    "button": {
      "transform": {},
      "floor_button": {
        "door": "gate"
      }
    },
    "crate": {
      "prefab": "prefabs/crate.json",
      "transform": {
        "position": [1, 2, 3]
      }
    },
    "gate": {
      "transform": {},
      "door": {},
      "rigid_body": {
        "motion": "kinematic"
      },
      "collider": {}
    }
  }
}
)";

constexpr std::string_view kCrate = R"({
  "version": 1,
  "components": {
    "transform": {
      "position": [0, 5, 0]
    },
    "visual": {
      "size": [2, 2, 2]
    }
  }
}
)";

struct Fixture {
    TempDir dir;
    std::filesystem::path file = dir / "assets/scenes/test.json";

    Fixture() {
        REQUIRE(nr::write_text_atomic(file, kScene));
        REQUIRE(nr::write_text_atomic(dir / "assets/prefabs/crate.json", kCrate));
    }

    Document open() {
        nr::Result<Document> document =
            Document::open(game::make_schema(), dir / "assets", "scenes/test.json");
        REQUIRE_MESSAGE(document, (document ? "" : document.error().to_string()));
        return *std::move(document);
    }

    std::string on_disk() { return nr::read_text(file).value_or("nothing"); }
};

Value vec(float x, float y, float z) {
    return nr::data::write(nr::Vec3{x, y, z});
}

nr::Vec3 position(const Document& document, std::string_view entity) {
    const nr::World& world = document.world();
    return world.registry.get<nr::Transform>(world.find(entity)).position;
}

std::string error_of(const nr::Result<void>& result) {
    return result ? "no error" : result.error().to_string();
}

} // namespace

TEST_CASE("editor: every scene of the game opens and saves as it was, byte by byte") {
    const std::filesystem::path assets = std::filesystem::path(NEAR_SOURCE_DIR) / "assets";
    size_t scenes = 0;
    for (const auto& entry : std::filesystem::directory_iterator(assets / "scenes")) {
        const std::string name = "scenes/" + nr::path_to_utf8(entry.path().filename());
        CAPTURE(name);
        const nr::Result<Document> document = Document::open(game::make_schema(), assets, name);
        REQUIRE_MESSAGE(document, (document ? "" : document.error().to_string()));
        CHECK(document->text() == nr::read_text(entry.path()).value_or("nothing"));
        CHECK(!document->changed());
        ++scenes;
    }
    CHECK(scenes > 0);
}

TEST_CASE("editor: a changed field is in the World and in the file, and the rest of the file is as it was") {
    Fixture fixture;
    Document document = fixture.open();
    REQUIRE(document.set("crate", "transform", "position", vec(1.f, 0.1f, 3.f)));
    CHECK(position(document, "crate") == nr::Vec3{1.f, 0.1f, 3.f});
    CHECK(document.changed());
    CHECK(fixture.on_disk() == kScene); // nothing is written before save()

    REQUIRE(document.save());
    CHECK(!document.changed());
    std::string expected(kScene);
    expected.replace(expected.find("[1, 2, 3]"), 9, "[1, 0.1, 3]");
    CHECK(fixture.on_disk() == expected);
}

TEST_CASE("editor: a value equal to the prefab's leaves the file, and reset brings it back") {
    Fixture fixture;
    Document document = fixture.open();
    // The scene says nothing about `visual`, which is all from the prefab.
    REQUIRE(document.set("crate", "visual", "size", vec(3.f, 3.f, 3.f)));
    CHECK(document.scene().find("entities")->find("crate")->find("visual") != nullptr);
    REQUIRE(document.reset("crate", "visual", "size"));
    CHECK(document.text() == kScene);

    REQUIRE(document.reset("crate", "transform", "position"));
    CHECK(position(document, "crate") == nr::Vec3{0.f, 5.f, 0.f});
    CHECK(document.scene().find("entities")->find("crate")->find("transform") == nullptr);

    // Nothing to go back to is not a step to undo.
    const std::string before(document.undo_label());
    REQUIRE(document.reset("gate", "transform", "position"));
    CHECK(document.undo_label() == before);
}

TEST_CASE("editor: a change that the scene cannot have is refused, with the reason, and nothing changes") {
    Fixture fixture;
    Document document = fixture.open();
    const auto refused = [&](std::string_view entity, std::string_view component, std::string_view field,
                             Value value, std::string_view reason) {
        const std::string error = error_of(document.set(entity, component, field, std::move(value)));
        CAPTURE(error);
        CHECK(error.find(reason) != std::string::npos);
        CHECK(document.text() == kScene);
        CHECK(document.undo_label().empty());
        CHECK(position(document, "crate") == nr::Vec3{1.f, 2.f, 3.f});
    };
    refused("crate", "transform", "position", Value::from_string("up"), "an array of 3 numbers");
    refused("crate", "transform", "size", vec(1.f, 1.f, 1.f), "unknown field 'size'");
    refused("crate", "visual", "model", Value::from_string("models/none.glb"), "models/none.glb");
    refused("button", "floor_button", "door", Value::from_string("window"), "window");
    refused("gate", "rigid_body", "motion", Value::from_string("fast"), "accepted: static");
    refused("barrel", "transform", "position", vec(0.f, 0.f, 0.f), "no entity 'barrel'");
    refused("gate", "visual", "size", vec(1.f, 1.f, 1.f), "has no component 'visual'");
    refused("gate", "color", "size", vec(1.f, 1.f, 1.f), "unknown component 'color'");
}

TEST_CASE("editor: undo and redo go through every change, back to the very text that was opened") {
    Fixture fixture;
    Document document = fixture.open();
    std::vector<std::string> texts{document.text()};
    for (int i = 0; i < 20; ++i) {
        REQUIRE(document.set("gate", "transform", "position", vec(0.f, static_cast<float>(i + 1), 0.f)));
        texts.push_back(document.text());
    }
    CHECK(document.undo_label() == "gate: transform.position");
    CHECK(document.redo_label().empty());
    for (size_t i = texts.size() - 1; i-- > 0;) {
        REQUIRE(document.undo());
        CHECK(document.text() == texts[i]);
    }
    CHECK(document.text() == kScene);
    CHECK(!document.changed());
    CHECK(document.undo_label().empty());
    REQUIRE(document.undo()); // nothing left: nothing happens
    for (size_t i = 1; i < texts.size(); ++i) {
        REQUIRE(document.redo());
        CHECK(document.text() == texts[i]);
    }
    CHECK(position(document, "gate").y == 20.f);

    // A new change after undoing leaves nothing to redo.
    REQUIRE(document.undo());
    REQUIRE(document.set("gate", "transform", "position", vec(7.f, 0.f, 0.f)));
    CHECK(document.redo_label().empty());
    REQUIRE(document.undo());
    CHECK(position(document, "gate").y == 19.f);
}

TEST_CASE("editor: a whole drag is one undo, and never takes the change before it along") {
    Fixture fixture;
    Document document = fixture.open();
    REQUIRE(document.set("gate", "transform", "position", vec(1.f, 0.f, 0.f)));
    // The first move of the drag may change nothing.
    REQUIRE(document.set("gate", "transform", "position", vec(1.f, 0.f, 0.f), 1));
    for (int i = 2; i < 50; ++i) {
        REQUIRE(document.set("gate", "transform", "position", vec(static_cast<float>(i), 0.f, 0.f), 1));
    }
    REQUIRE(document.set("gate", "transform", "position", vec(80.f, 0.f, 0.f), 2));
    REQUIRE(document.undo());
    CHECK(position(document, "gate").x == 49.f);
    REQUIRE(document.undo());
    CHECK(position(document, "gate").x == 1.f);
    REQUIRE(document.undo());
    CHECK(position(document, "gate").x == 0.f);
}

TEST_CASE("editor: saving does not write over what somebody else wrote meanwhile") {
    Fixture fixture;
    Document document = fixture.open();
    REQUIRE(document.set("gate", "transform", "position", vec(1.f, 0.f, 0.f)));
    std::string other(kScene);
    other.replace(other.find("[1, 2, 3]"), 9, "[9, 9, 9]");
    REQUIRE(nr::write_text_atomic(fixture.file, other));
    CHECK(error_of(document.save()).find("somebody changed it") != std::string::npos);
    CHECK(fixture.on_disk() == other);
    CHECK(document.changed()); // the work is still here

    std::filesystem::remove(fixture.file);
    CHECK(error_of(document.save()).find("can no longer be read") != std::string::npos);
    CHECK(!std::filesystem::exists(fixture.file));
}

TEST_CASE("editor: a file that is not canonical is not rewritten just for being opened") {
    Fixture fixture;
    const std::string messy = R"({"version":1,"entities":{"b":{"transform":{}},"a":{"transform":{}}}})";
    REQUIRE(nr::write_text_atomic(fixture.file, messy));
    Document document = fixture.open();
    CHECK(!document.changed());
    REQUIRE(document.save());
    CHECK(fixture.on_disk() == messy);
    REQUIRE(document.set("a", "transform", "position", vec(1.f, 0.f, 0.f)));
    REQUIRE(document.save());
    CHECK(fixture.on_disk() == document.text());
    // And once more, over what it wrote itself.
    REQUIRE(document.undo());
    REQUIRE(document.save());
    CHECK(fixture.on_disk() == document.text());
}

TEST_CASE("editor: a scene with a problem does not open, and the error has the line") {
    Fixture fixture;
    std::string broken(kScene);
    broken.replace(broken.find("\"position\""), 10, "\"positoin\"");
    REQUIRE(nr::write_text_atomic(fixture.file, broken));
    const nr::Result<Document> document =
        Document::open(game::make_schema(), fixture.dir / "assets", "scenes/test.json");
    REQUIRE(!document);
    CHECK(document.error().to_string().find("scenes/test.json:13:") != std::string::npos);

    CHECK(!Document::open(game::make_schema(), fixture.dir / "assets", "scenes/none.json"));
    CHECK(!Document::open(game::make_schema(), fixture.dir / "assets", "../secret.json"));
}

TEST_CASE("editor: what somebody else writes appears, keeps what can be undone, and can itself be undone") {
    Fixture fixture;
    Document document = fixture.open();
    CHECK(document.refresh() == nr::editor::Disk::Same);
    REQUIRE(document.set("gate", "transform", "position", vec(1.f, 0.f, 0.f)));
    REQUIRE(document.save());
    CHECK(document.refresh() == nr::editor::Disk::Same); // its own writing is not news

    std::string other = document.text();
    other.replace(other.find("[1, 2, 3]"), 9, "[9, 9, 9]");
    REQUIRE(nr::write_text_atomic(fixture.file, other));
    CHECK(document.refresh() == nr::editor::Disk::Reloaded);
    CHECK(document.text() == other);
    CHECK(!document.changed());
    REQUIRE(document.undo());
    CHECK(position(document, "crate") == nr::Vec3{1.f, 2.f, 3.f});
    CHECK(document.changed());
    REQUIRE(document.undo());
    CHECK(document.text() == kScene);
    REQUIRE(document.save()); // over the other, which was seen
    CHECK(fixture.on_disk() == kScene);
}

TEST_CASE("editor: when both changed nothing is lost, whichever is chosen") {
    Fixture fixture;
    std::string other(kScene);
    other.replace(other.find("[1, 2, 3]"), 9, "[9, 9, 9]");
    for (const bool mine : {true, false}) {
        CAPTURE(mine);
        REQUIRE(nr::write_text_atomic(fixture.file, kScene));
        Document document = fixture.open();
        REQUIRE(document.set("gate", "transform", "position", vec(1.f, 0.f, 0.f)));
        const std::string here = document.text();
        REQUIRE(nr::write_text_atomic(fixture.file, other));
        CHECK(document.refresh() == nr::editor::Disk::Conflict);
        CHECK(document.text() == here);
        CHECK(!document.save());
        if (mine) {
            REQUIRE(document.keep_mine());
            CHECK(document.changed());
            REQUIRE(document.save());
            CHECK(fixture.on_disk() == here);
        } else {
            REQUIRE(document.take_disk());
            CHECK(!document.changed());
            CHECK(document.text() == other);
            REQUIRE(document.undo());
            CHECK(document.text() == here);
        }
    }
}

TEST_CASE("editor: a broken file is told, never taken and never written over") {
    Fixture fixture;
    Document document = fixture.open();
    REQUIRE(nr::write_text_atomic(fixture.file, "{ \"version\": 1,"));
    const nr::Result<nr::editor::Disk> found = document.refresh();
    REQUIRE(!found);
    CHECK(found.error().to_string().find("scenes/test.json:1:") != std::string::npos);
    CHECK(document.text() == kScene);
    REQUIRE(document.set("gate", "transform", "position", vec(1.f, 0.f, 0.f)));
    CHECK(!document.save());
    // Unless told to.
    REQUIRE(document.keep_mine());
    REQUIRE(document.save());
    CHECK(fixture.on_disk() == document.text());
}

TEST_CASE("editor: a prefab that changes changes the scene, without making it something to save") {
    Fixture fixture;
    const auto prefab = [&](std::string_view from, std::string_view to) {
        std::string text(kCrate);
        text.replace(text.find(from), from.size(), to);
        REQUIRE(nr::write_text_atomic(fixture.dir / "assets/prefabs/crate.json", text));
    };
    Document document = fixture.open();
    CHECK(document.reload_prefab("prefabs/other.json") == false);
    const auto size = [&] {
        const nr::World& world = document.world();
        return world.registry.get<nr::Visual>(world.find("crate")).size;
    };
    prefab("[2, 2, 2]", "[4, 4, 4]");
    CHECK(document.reload_prefab("prefabs/crate.json") == true);
    CHECK(size() == nr::Vec3(4.f));
    CHECK(position(document, "crate") == nr::Vec3{1.f, 2.f, 3.f});
    CHECK(!document.changed());

    // Now the scene says the same as the prefab.
    prefab("[0, 5, 0]", "[1, 2, 3]");
    CHECK(document.reload_prefab("prefabs/crate.json") == true);
    CHECK(position(document, "crate") == nr::Vec3{1.f, 2.f, 3.f});
    CHECK(!document.changed());

    prefab("\"size\"", "\"sise\"");
    CHECK(!document.reload_prefab("prefabs/crate.json"));
    CHECK(size() == nr::Vec3(2.f));
    REQUIRE(document.set("gate", "transform", "position", vec(1.f, 0.f, 0.f)));
}

TEST_CASE("editor: an entity is created, duplicated and erased, each in one step") {
    Fixture fixture;
    Document document = fixture.open();
    REQUIRE(document.create("lamp", nr::json::Value::object()));
    CHECK(document.world().find("lamp") != nr::kNoEntity);
    CHECK(!document.create("lamp", nr::json::Value::object()));
    CHECK(!document.create("", nr::json::Value::object()));
    CHECK(document.duplicate("crate") == std::string("crate_02"));
    CHECK(document.duplicate("crate_02") == std::string("crate_03"));
    CHECK(position(document, "crate_03") == nr::Vec3{1.f, 2.f, 3.f});
    CHECK(document.free_name("crate_99") == "crate_99");
    CHECK(document.free_name("nobody") == "nobody");
    CHECK(!document.duplicate("nobody"));
    REQUIRE(document.erase("crate_02"));
    CHECK(document.world().find("crate_02") == nr::kNoEntity);
    CHECK(document.undo_label() == "apagar crate_02");
    for (int i = 0; i < 4; ++i) {
        REQUIRE(document.undo());
    }
    CHECK(document.text() == kScene);
}

namespace {

constexpr std::string_view kCited = R"({
  "version": 1,
  "entities": {
    "button": {
      "transform": {},
      "floor_button": {
        "door": "gate"
      }
    },
    "gate": {
      "transform": {},
      "door": {}
    }
  }
}
)";

} // namespace

TEST_CASE("editor: who is cited is not erased, and a new name reaches those who cite it") {
    Fixture fixture;
    REQUIRE(nr::write_text_atomic(fixture.file, kCited));
    Document document = fixture.open();
    const nr::Result<void> erased = document.erase("gate");
    REQUIRE(!erased);
    CHECK(erased.error().message.find("button: floor_button.door") != std::string::npos);
    CHECK(document.text() == kCited);

    CHECK(!document.rename("gate", "button"));
    CHECK(!document.rename("gate", ""));
    CHECK(!document.rename("nobody", "other"));
    REQUIRE(document.rename("gate", "gate"));
    CHECK(!document.changed());
    REQUIRE(document.rename("gate", "portal"));
    CHECK(document.text().find("\"door\": \"portal\"") != std::string::npos);
    CHECK(document.text().find("gate") == std::string::npos);
    REQUIRE(document.undo());
    CHECK(document.text() == kCited);

    REQUIRE(document.erase("button"));
    REQUIRE(document.erase("gate"));
}

TEST_CASE("editor: components come and go, also those of the prefab") {
    Fixture fixture;
    Document document = fixture.open();
    CHECK(!document.add_component("crate", "transform"));
    CHECK(!document.add_component("crate", "wings"));
    CHECK(!document.remove_component("gate", "visual"));

    // Of the prefab: the scene says it is out, and then nothing again.
    const std::string before = document.text();
    REQUIRE(document.remove_component("crate", "visual"));
    CHECK(document.text().find("\"visual\": null") != std::string::npos);
    CHECK(!document.world().registry.all_of<nr::Visual>(document.world().find("crate")));
    REQUIRE(document.add_component("crate", "visual"));
    CHECK(document.text() == before);

    REQUIRE(document.add_component("crate", "light"));
    CHECK(document.world().registry.get<nr::Light>(document.world().find("crate")).range > 0.f);
    REQUIRE(document.remove_component("crate", "light"));
    CHECK(document.text() == before);
}

TEST_CASE("editor: every component of the game can be put in a new entity") {
    nr::Result<Document> document =
        Document::open(game::make_schema(), asset_folders().assets, "scenes/sandbox.json");
    REQUIRE(document);
    for (const nr::ComponentType& type : document->components().types()) {
        CAPTURE(type.name);
        // Those that not every scene accepts say why; none is refused for lacking a value.
        const std::string name = "with_" + type.name;
        REQUIRE(document->create(name, nr::json::Value::object()));
        const nr::Result<void> added = document->add_component(name, type.name);
        CHECK_MESSAGE(added, (added ? "" : added.error().to_string()));
    }
}
