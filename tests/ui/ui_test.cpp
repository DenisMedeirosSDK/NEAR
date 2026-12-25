// Documents without a GPU, except for the reference picture.

#include "core/file.h"
#include "core/log.h"
#include "render/renderer.h"
#include "support/cooked.h"
#include "support/gpu.h"
#include "support/reference.h"
#include "support/temp_dir.h"
#include "ui/ui.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <format>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;

namespace {

constexpr ui::Place kScreen{.width = 640, .height = 360};

json::Value parsed(std::string_view text) {
    const Result<json::Value> value = json::parse(text, "test");
    REQUIRE(value);
    return *value;
}

template <class T>
T must(Result<T> result) {
    REQUIRE_MESSAGE(result, (result ? "" : result.error().to_string()));
    return *std::move(result);
}

// A folder of assets with the project's fonts and basic style.
struct Folder {
    TempDir dir;
    std::unique_ptr<ui::Ui> ui;

    Folder() {
        std::filesystem::create_directories(dir / "ui");
        std::filesystem::copy(asset_folders().assets / "ui" / "fonts", dir / "ui" / "fonts");
        std::filesystem::copy(asset_folders().assets / "ui" / "base.rcss", dir / "ui" / "base.rcss");
        ui = must(ui::Ui::create({.assets = dir / "", .cooked = dir / "cooked"}));
    }

    void write(std::string_view path, std::string_view text) const {
        REQUIRE(write_text_atomic(dir / "" / path_from_utf8(path), text));
    }

    // With `body` on line 7 of the document.
    Result<std::unique_ptr<ui::Document>> open(std::string_view body, std::string_view data = "{}",
                                               std::string_view style = "") const {
        write("ui/test.rml", std::format("<rml>\n<head>\n<link type=\"text/rcss\" href=\"base.rcss\"/>\n"
                                         "<style>{}</style>\n</head>\n<body data-model=\"data\">\n{}\n"
                                         "</body>\n</rml>\n",
                                         style, body));
        return ui->open("ui/test.rml", parsed(data), kScreen);
    }

    std::string problem(std::string_view body, std::string_view data = "{}",
                        std::string_view style = "") const {
        const Result<std::unique_ptr<ui::Document>> document = open(body, data, style);
        return document ? "no problem" : document.error().message;
    }
};

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

} // namespace

TEST_CASE("ui: a document that is wrong says the file and the line") {
    const Folder folder;
    const auto check = [&](std::string_view found, std::string_view start, std::string_view part) {
        CAPTURE(found);
        CHECK(found.starts_with(start));
        CHECK(contains(found, part));
    };
    check(folder.problem("<p>one</div>"), "ui/test.rml:7: ", "mismatched");
    check(folder.problem("<p>one\n<p>two</p>"), "ui/test.rml:", "expecting 'p'");
    check(folder.problem("<p"), "ui/test.rml:", "");
    check(folder.problem("<p>one</p>", "{}", "p { colour: red; }"), "ui/test.rml:4: ", "colour");
    check(folder.problem("<p>one</p>", "{}", "\n\np { color: rde; }"), "ui/test.rml:6: ", "rde");
    check(folder.problem("<p style=\"colour: red\">one</p>"), "ui/test.rml", "colour");
    check(folder.problem("<p>{{ score }}</p>"), "ui/test.rml:7: ", "score");
    check(folder.problem("<p>{{ player.name }}</p>", R"({"player": {"points": 3}})"), "ui/test.rml",
          "'name'");
    check(folder.problem("<p>\n{{ score + }}</p>", R"({"score": 3})"), "ui/test.rml:8: ", "expression");
    check(folder.problem("<img src=\"nothing.png\"/>"), "ui/test.rml", "ui/nothing.png");
    check(folder.problem("<p>one</p>", "{}", "p { filter: blur(3dp); }"), "ui/test.rml", "filter");
    check(folder.problem("<p>one</p>", "{}", "p { font-family: Nothing; }"), "ui/test.rml:4: ", "'Nothing'");

    folder.write("ui/other.rcss", "p {\n    color: red;\n    width: wide;\n}\n");
    folder.write("ui/linked.rml", "<rml><head><link type=\"text/rcss\" href=\"other.rcss\"/></head>"
                                  "<body></body></rml>");
    const Result<std::unique_ptr<ui::Document>> linked =
        folder.ui->open("ui/linked.rml", json::Value::object(), kScreen);
    REQUIRE_FALSE(linked);
    check(linked.error().message, "ui/other.rcss:3: ", "wide");

    const Result<std::unique_ptr<ui::Document>> missing =
        folder.ui->open("ui/missing.rml", json::Value::object(), kScreen);
    REQUIRE_FALSE(missing);
    CHECK(contains(missing.error().message, "missing.rml"));
    // And the problems of one do not reach the next.
    CHECK(folder.problem("<p>one</p>") == "no problem");
}

TEST_CASE("ui: nothing is laid out again while the data stays the same") {
    const Folder folder;
    const std::unique_ptr<ui::Document> document =
        must(folder.open("<p>{{ name }}: {{ points }}</p><p data-for=\"x : list\">{{ x }}</p>",
                         R"({"name": "Ana", "points": 3, "list": [1, 2]})"));
    render::UiLayer first;
    document->draw(first);
    CHECK_FALSE(first.indices.empty());
    const ui::Work opened = document->work();

    render::UiLayer layer;
    for (int frame = 0; frame < 10; ++frame) {
        layer.clear();
        folder.ui->begin_frame(1.f / 60.f);
        document->set_data(parsed(R"({"name": "Ana", "points": 3, "list": [1, 2]})"));
        document->place(kScreen);
        document->draw(layer);
    }
    CHECK(document->work().layouts == opened.layouts);
    CHECK(document->work().geometries == opened.geometries);
    CHECK(layer.indices.size() == first.indices.size());

    document->set_data(parsed(R"({"name": "Ana", "points": 12, "list": [1, 2, 3]})"));
    layer.clear();
    document->draw(layer);
    CHECK(document->work().layouts > opened.layouts);
    CHECK(document->work().geometries > opened.geometries);
    CHECK(layer.indices.size() == first.indices.size() + 2 * size_t{6}); // two letters more
}

TEST_CASE("ui: a list gets shorter without asking for what left it") {
    const Folder folder;
    const std::unique_ptr<ui::Document> document = must(folder.open(
        "<p data-for=\"x : list\" data-class-big=\"x.big\" data-style-color=\"x.color\">{{ x.name }}</p>",
        R"({"list": []})"));
    const auto list = [](int count) {
        json::Value data = json::Value::object();
        json::Value& items = data.add("list", json::Value::array());
        for (int i = 0; i < count; ++i) {
            items.push(parsed(R"({"big": true, "color": "#ff0000", "name": "Ana"})"));
        }
        return data;
    };
    const std::vector<std::string> before = log::recent();
    render::UiLayer layer;
    // More than once, because what went wrong depended on addresses.
    for (int i = 0; i < 20; ++i) {
        for (const int count : {8, 1}) {
            document->set_data(list(count));
            document->draw(layer);
        }
    }
    const std::vector<std::string> after = log::recent();
    CHECK(after.size() == before.size());
    CHECK_MESSAGE(after == before, (after.empty() ? "" : after.back()));
}

TEST_CASE("ui: a document stays in its place") {
    const Folder folder;
    const std::unique_ptr<ui::Document> document =
        must(folder.open("<div id=\"box\"></div>", "{}",
                         "#box { width: 100dp; height: 5000dp; background-color: #ff000080; }"));
    document->place({.x = 100, .y = 50, .width = 200, .height = 80, .scale = 2.f});
    render::UiLayer layer;
    document->draw(layer);
    REQUIRE(layer.draws.size() == 1);
    CHECK(layer.draws[0].clip == render::UiClip{.left = 100, .top = 50, .right = 300, .bottom = 130});
    float left = 1e9f;
    float right = 0.f;
    for (const render::UiVertex& vertex : layer.vertices) {
        left = std::min(left, vertex.position.x);
        right = std::max(right, vertex.position.x);
        CHECK(vertex.color == 0x800000ff); // straight alpha
    }
    CHECK(left == doctest::Approx(100.f));
    CHECK(right == doctest::Approx(300.f));

    document->place({.width = 0, .height = 0});
    layer.clear();
    document->draw(layer);
    CHECK(layer.draws.empty());
}

TEST_CASE("ui: every document of the game opens with its example") {
    const std::vector<std::string> problems = ui::check_documents(asset_folders().assets, cooked_assets());
    CHECK_MESSAGE(problems.empty(), (problems.empty() ? "" : problems.front()));
}

TEST_CASE("image: a document, alone and in two halves of the screen") {
    std::optional<render::Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const game::Folders folders = asset_folders();
    const std::unique_ptr<ui::Ui> ui =
        must(ui::Ui::create({.assets = folders.assets, .cooked = folders.cooked, .renderer = &*renderer}));
    const json::Value data = must(ui::example_data(folders.assets, "ui/sample.rml"));
    const std::unique_ptr<ui::Document> one =
        must(ui->open("ui/sample.rml", data, {.width = 960, .height = 540, .scale = ui::scale_for(540)}));
    render::Frame frame;
    one->draw(frame.ui);
    check_reference("ui_sample", must(renderer->capture(frame, {.width = 960, .height = 540})),
                    renderer->gpu());

    // The second needs letters of another size, and the first gives up its own in the same frame.
    const std::unique_ptr<ui::Document> two =
        must(ui->open("ui/sample.rml", data, {.x = 480, .width = 480, .height = 270, .scale = 0.25f}));
    for (const float scale : {0.3f, 0.55f}) {
        ui->begin_frame(1.f / 60.f);
        frame.ui.clear();
        one->place({.width = 480, .height = 270, .scale = scale});
        one->draw(frame.ui);
        two->draw(frame.ui);
        const Result<assets::Picture> picture = renderer->capture(frame, {.width = 960, .height = 270});
        REQUIRE(picture);
    }
}
