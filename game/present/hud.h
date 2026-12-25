#pragma once

// What each player reads over its part of the screen: points, time and what is going on in the match. The
// words and their looks are in assets/ui/hud.rml, one document for each view; this gives them their data.

#include "core/error.h"
#include "data/json.h"
#include "platform/platform.h"
#include "render/frame.h"
#include "sim/world.h"
#include "ui/ui.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace game {

// What ui/hud.rml shows to the player of a slot, as in ui/hud.json. The scene must have a match.
nr::json::Value hud_data(const nr::World& world, uint8_t slot);

class Hud {
public:
    // The interface must outlive it. Fails when a document is not valid.
    static nr::Result<Hud> open(nr::ui::Ui& ui);

    // A file in assets/ changed: reads the documents again when one of them uses it. False when none does.
    // When the new one is not valid, the one before stays.
    nr::Result<bool> reload(std::string_view path);

    // `views` are the players' as they are drawn. Draws nothing when the scene has no match. The first time
    // at each size takes up to half a second, because it also draws every letter that may be needed later.
    void draw(const nr::World& world, std::span<const nr::render::View> views, nr::platform::Extent size,
              nr::render::UiLayer& out);

    // What game::Flow describes, over everything. open_menu() comes first, with what the menu shows then.
    nr::Result<void> open_menu(const nr::json::Value& data);
    void draw_menu(const nr::json::Value& data, nr::platform::Extent size, nr::render::UiLayer& out);

    // For the person who runs the game and not for a player: one line, when it is not empty, and what is
    // wrong with files that were just changed.
    void draw_notes(std::string_view notice, std::span<const std::string> problems, nr::platform::Extent size,
                    nr::render::UiLayer& out);

private:
    struct Documents {
        std::array<std::unique_ptr<nr::ui::Document>, nr::kMaxPlayers> players;
        std::unique_ptr<nr::ui::Document> menu;
        std::unique_ptr<nr::ui::Document> notes;
    };

    explicit Hud(nr::ui::Ui& ui)
        : ui_(&ui) {}

    nr::Result<Documents> open_all() const;
    static void prepare_letters(nr::ui::Document& document, int32_t countdown);

    nr::ui::Ui* ui_;
    std::optional<nr::json::Value> menu_; // the last, once it is open
    Documents documents_;
    float prepared_ = 0.f; // the scale of the letters that are ready
};

} // namespace game
