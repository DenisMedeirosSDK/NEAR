#pragma once

// The camera of the editor, and what the pointer is over. Knows neither window nor interface.

#include "core/math.h"
#include "game/present/extract.h"
#include "platform/platform.h"
#include "render/frame.h"

#include <optional>
#include <vector>

namespace nr::editor {

// Flies anywhere and never rolls. 0 looks to -Z; positive turns left and up.
struct FlyCamera {
    Vec3 position{0.f};
    float yaw = 0.f;
    float pitch = 0.f;
    float fov_y = deg_to_rad(60.f);

    // Looks as the other does, without its roll.
    static FlyCamera from(const render::Camera& camera);

    render::Camera camera() const;
    // Pixels of the mouse.
    void turn(const Vec2& motion);
    // Meters to the right, up in the world, and ahead.
    void move(const Vec3& by);
    // From where it is looking, as near as shows the whole box.
    void look_at(const game::Box& box);
};

struct Ray {
    Vec3 origin{0.f};
    Vec3 direction{0.f, 0.f, -1.f}; // unit
};

// Through a pixel of the picture. None when it is outside of the view.
std::optional<Ray> ray_through(const render::View& view, platform::Extent picture, const Vec2& pixel);

// Meters to where the ray enters the box. None when it misses, or when it starts inside: who is in a room
// points at what is in it, not at the room.
std::optional<float> enters(const Ray& ray, const game::Box& box);

// The twelve edges.
void add_edges(const game::Box& box, const Vec3& color, std::vector<render::Line>& lines);

} // namespace nr::editor
