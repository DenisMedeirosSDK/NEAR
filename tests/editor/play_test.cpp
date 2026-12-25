// Opens the real game, without a window, a GPU or sound.

#include "core/file.h"
#include "editor/document.h"
#include "editor/play.h"
#include "game/sim/schema.h"
#include "platform/platform.h"
#include "platform/program.h"
#include "support/cooked.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using nr::editor::Document;
using nr::editor::Play;

namespace {

Document sandbox() {
    nr::Result<Document> document =
        Document::open(game::make_schema(), asset_folders().assets, "scenes/sandbox.json");
    REQUIRE(document);
    return std::move(*document);
}

nr::editor::PlaySettings quiet(const TempDir& dir, std::vector<std::string> more) {
    nr::editor::PlaySettings settings{.game = nr::path_from_utf8(NEAR_GAME),
                                      .drafts = dir / "drafts",
                                      .arguments = {"--assets", nr::path_to_utf8(asset_folders().assets),
                                                    "--cooked", nr::path_to_utf8(asset_folders().cooked),
                                                    "--video-driver", "offscreen", "--no-render", "--mute"}};
    for (std::string& argument : more) {
        settings.arguments.push_back(std::move(argument));
    }
    return settings;
}

std::optional<int> wait(Play& play) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (std::chrono::steady_clock::now() < until) {
        if (const std::optional<int> code = play.ended()) {
            return code;
        }
        nr::platform::Platform::sleep(0.01);
    }
    return std::nullopt;
}

} // namespace

TEST_CASE("editor: the game plays the scene as it is here, saved or not") {
    const TempDir dir;
    Document document = sandbox();
    Play play(quiet(dir, {"--frames", "5"}));
    REQUIRE(play.start(document, 2));
    CHECK(play.running());
    CHECK(wait(play) == 0);
    CHECK(!play.running());
    CHECK(!play.ended()); // told once
    CHECK(!std::filesystem::exists(dir / "drafts"));

    REQUIRE(document.erase("walker"));
    REQUIRE(play.start(document, 0));
    CHECK(wait(play) == 0);
    std::vector<std::filesystem::path> drafts;
    for (const auto& entry : std::filesystem::directory_iterator(dir / "drafts")) {
        drafts.push_back(entry.path());
    }
    REQUIRE(drafts.size() == 1);
    CHECK(nr::read_text(drafts.front()) == document.text());
}

TEST_CASE("editor: a game that fails or is stopped leaves the editor as it was") {
    const TempDir dir;
    const Document document = sandbox();
    Play broken(quiet(dir, {"--no-such-option", "1"}));
    REQUIRE(broken.start(document, 0));
    const std::optional<int> code = wait(broken);
    REQUIRE(code);
    CHECK(*code != 0);

    // It would run until its window closes. Another start takes its place, and the end of `play` ends it.
    Play play(quiet(dir, {}));
    REQUIRE(play.start(document, 0));
    REQUIRE(play.start(document, 0));
    CHECK(play.running());
    CHECK(!play.ended());
    play.stop();
    CHECK(!play.running());

    Play none({.game = dir / "none.exe", .drafts = dir / "drafts", .arguments = {}});
    CHECK(!none.start(document, 0));
    CHECK(!none.running());
    CHECK(!Play({}).possible());
}
