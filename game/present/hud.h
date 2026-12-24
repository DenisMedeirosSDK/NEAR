#pragma once

// What each player reads over its part of the screen: points, time and what is going on in the match.

#include "platform/platform.h"
#include "render/frame.h"
#include "sim/world.h"

#include <span>
#include <string>

namespace game {

// Between Renderer::begin_ui and Renderer::draw or capture. `views` are the players' as they are drawn, or
// empty when nobody plays yet. Draws nothing when the scene has no match.
void draw_hud(const nr::World& world, std::span<const nr::render::View> views, nr::platform::Extent size);

// One line at the bottom of the screen, for the person and not for a player.
void draw_notice(const std::string& line, nr::platform::Extent size);

// What is wrong with a file that was just changed, over the game until it is fixed.
void draw_problem(const std::string& text, nr::platform::Extent size);

} // namespace game
