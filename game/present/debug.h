#pragma once

// Tools for whoever develops the game, person or AI. They read the simulation and never change it.

#include "core/error.h"
#include "render/renderer.h"
#include "sim/world.h"

#include <array>
#include <cstddef>

namespace game {

// The colliders as the physics has them, as lines of the frame: grey-blue for static, violet for kinematic,
// green for dynamic awake, dark blue for asleep and orange for sensors. Replaces what was in frame.lines.
void add_colliders(const nr::World& world, nr::render::Frame& frame);

// Where players can walk, as lines over the ground, added to frame.lines: yellow at the border, blue between
// polygons and magenta around doors.
nr::Result<void> add_walking_mesh(const nr::World& world, nr::render::Frame& frame);

// The window that F1 opens in near_game.
struct DebugPanel {
    bool open = false;
    bool colliders = false;
    std::array<float, 120> frame_ms{}; // a ring
    size_t next = 0;
};

// Between Renderer::begin_ui and Renderer::draw.
void draw_debug_panel(DebugPanel& panel, const nr::World& world, const nr::render::Renderer& renderer);

} // namespace game
