#pragma once

// What to draw in one frame, as plain data: the renderer never sees the World (docs/ARQUITETURA.md, section
// 8).

#include "assets/effect.h"
#include "assets/mesh.h"
#include "assets/quality.h"
#include "core/math.h"
#include "render/ui.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace nr::render {

// Things loaded into the renderer. The default material is plain white.
struct MeshId {
    uint32_t index = UINT32_MAX;
};

struct MaterialId {
    uint32_t index = 0;

    bool operator==(const MaterialId&) const = default;
};

// Metal and roughness as in glTF. Each texture multiplies the numbers next to it.
struct Material {
    Vec4 base_color{1.f}; // linear
    Vec3 emission{0.f};   // linear, and may be above 1
    float metallic = 0.f;
    float roughness = 0.6f;
    TextureId color_texture;
    TextureId surface_texture; // red: occlusion; green: roughness; blue: metallic
    TextureId normal_texture;
    TextureId emission_texture;
    // Meters for each repetition of the textures on a box; 0 for where the mesh puts them.
    float tile_meters = 0.f;
};

// What a loaded model is drawn with: one instance for each part, at the same place.
struct Part {
    MeshId mesh;
    MaterialId material;
};

struct Instance {
    Mat4 transform{1.f}; // to the world
    Vec4 tint{1.f};      // linear; multiplies the material's color
    MeshId mesh;
    MaterialId material;
    bool shadow = true; // whether it stops the light
    // The pose of a mesh with a skin, in Frame::joints: as many as its skeleton has. Without them, it stays
    // as it was made. The parts of a model may share a pose.
    uint32_t first_joint = 0;
    uint32_t joint_count = 0;
};

struct Camera {
    Vec3 position{0.f};
    Quat rotation = quat_from_xyzw(0.f, 0.f, 0.f, 1.f); // looks down -Z
    float fov_y = deg_to_rad(60.f);
    float z_near = 0.1f;
};

Camera look_from(const Vec3& position, const Vec3& target);
Mat4 world_to_clip(const Camera& camera, float aspect);

// Part of the picture, from the top left, in fractions of its size.
struct Rect {
    float x = 0.f;
    float y = 0.f;
    float width = 1.f;
    float height = 1.f;
};

// One camera on one part of the screen. A single player is a list with one View.
struct View {
    Camera camera;
    Rect rect;
    uint8_t slot = 0; // the PlayerSlot looking through it
};

// The screen divided between 1 to 4 players: whole, left and right halves, or quarters, with one left black
// for 3. The renderer draws a thin black line between views.
std::vector<Rect> split_screen(uint32_t players);

struct Sun {
    Vec3 direction{-0.4f, -1.f, -0.6f}; // of the light, from the sun
    Vec3 color{2.6f, 2.5f, 2.3f};
    Vec3 ambient{0.25f, 0.28f, 0.33f};
};

// Reaches no farther than `range`, where it fades to nothing. The same in every view.
struct Light {
    Vec3 position{0.f};
    float range = 1.f;
    Vec3 color{1.f}; // linear, at one meter; may be above 1
    // A spot has the cosines of half of its angles: full light inside `cos_inner` and none outside
    // `cos_outer`. With the defaults it shines everywhere.
    Vec3 direction{0.f, -1.f, 0.f}; // unit
    float cos_inner = -2.f;
    float cos_outer = -3.f;
    bool shadow = false;
};

// A square that always faces the camera. Transparent, hidden by what is in front, and without a shadow.
struct Particle {
    Vec3 position{0.f};
    float size = 0.1f; // meters across
    Vec3 color{1.f};   // linear
    float opacity = 1.f;
    Vec3 stretch{0.f};    // meters longer, in this direction
    float glow = 0.f;     // 0 covers what is behind, 1 only adds light to it
    float angle = 0.f;    // radians, when it is not stretched
    float strength = 0.f; // of its own light; 0 is lit by the scene
    assets::ParticleShape shape = assets::ParticleShape::Soft;
    float rank = 0.f; // 0..1: appears only when Quality::particles is more than this
};

// For debugging: one pixel wide, darker where something is in front of it.
struct Line {
    Vec3 from{0.f};
    Vec3 to{0.f};
    Vec3 color{1.f}; // linear
};

struct Frame {
    std::vector<Instance> instances;
    std::vector<Mat4> joints; // from where the vertices were made to the pose (assets::to_skin)
    std::vector<Light> lights;
    std::vector<Particle> particles; // in any order
    std::vector<Line> lines;
    std::vector<View> views;
    Sun sun;
    Vec3 sky{0.0566f, 0.0666f, 0.0866f}; // linear; what is behind everything
    // Multiplies the light before it is fit into what a screen shows.
    float exposure = 1.f;
    assets::Quality quality; // by the number of views: assets::QualityProfile
    UiLayer ui;              // over every view, and under the debug interface
};

// What one view of the last frame drew.
struct ViewStats {
    uint32_t instances = 0;
    uint32_t draws = 0;
    uint64_t triangles = 0;
    uint32_t particles = 0;
};

// The planes of a view, normals inward. There is no far plane.
struct Frustum {
    std::array<Vec4, 5> planes;

    explicit Frustum(const Mat4& world_to_clip);

    // False only when nothing of the sphere is inside.
    bool touches(const assets::Sphere& sphere) const;
};

// How many pixels one meter covers at the nearest point of the sphere, in a view `height` pixels high.
float pixels_per_meter(const Camera& camera, float height, const assets::Sphere& sphere);

// The simplest detail whose surface moves less than one pixel. `pixels_per_unit` is in the mesh's units.
size_t choose_lod(std::span<const assets::Lod> lods, float pixels_per_unit);

// The sphere after a transform with any scale.
assets::Sphere transformed(const assets::Sphere& sphere, const Mat4& transform);

} // namespace nr::render
