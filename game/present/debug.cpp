#include "game/present/debug.h"

#include "physics/physics.h"

#include <imgui.h>

#include <algorithm>
#include <format>
#include <string>
#include <vector>

namespace game {

namespace {

nr::Vec3 color_of(nr::physics::DebugKind kind) {
    switch (kind) {
    case nr::physics::DebugKind::Static:
        return {0.25f, 0.45f, 0.6f};
    case nr::physics::DebugKind::Kinematic:
        return {0.7f, 0.2f, 0.9f};
    case nr::physics::DebugKind::Awake:
        return {0.1f, 1.f, 0.15f};
    case nr::physics::DebugKind::Asleep:
        return {0.05f, 0.15f, 1.f};
    case nr::physics::DebugKind::Sensor:
        return {1.f, 0.35f, 0.05f};
    }
    return {1.f, 1.f, 1.f};
}

void text(const std::string& line) {
    ImGui::TextUnformatted(line.data(), line.data() + line.size());
}

} // namespace

void add_colliders(const nr::World& world, nr::render::Frame& frame) {
    std::vector<nr::physics::DebugLine> lines;
    nr::physics::debug_lines(world, lines);
    frame.lines.clear();
    frame.lines.reserve(lines.size());
    for (const nr::physics::DebugLine& line : lines) {
        frame.lines.push_back({.from = line.from, .to = line.to, .color = color_of(line.kind)});
    }
}

void draw_debug_panel(DebugPanel& panel, const nr::World& world, const nr::render::Renderer& renderer) {
    ImGui::SetNextWindowPos({12.f, 12.f}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("NEAR (F1)", &panel.open, ImGuiWindowFlags_AlwaysAutoResize)) {
        const size_t last = (panel.next + panel.frame_ms.size() - 1) % panel.frame_ms.size();
        const float worst = *std::ranges::max_element(panel.frame_ms);
        text(std::format("frame {:5.2f} ms, worst of {}: {:.2f} ms", panel.frame_ms[last],
                         panel.frame_ms.size(), worst));
        ImGui::PlotLines("##frame_ms", panel.frame_ms.data(), static_cast<int>(panel.frame_ms.size()),
                         static_cast<int>(panel.next), nullptr, 0.f, std::max(20.f, worst), {300.f, 50.f});
        ImGui::Separator();
        text(std::string(renderer.gpu()));
        for (const nr::render::GpuTime& time : renderer.gpu_times()) {
            text(std::format("{:<8} {:6.3f} ms", time.pass, time.milliseconds));
        }
        for (const nr::render::ViewStats& view : renderer.view_stats()) {
            text(std::format("view: {} instances, {} draws, {} triangles", view.instances, view.draws,
                             view.triangles));
        }
        text(std::format("memory {:.1f} MiB", static_cast<double>(renderer.gpu_memory_bytes()) / (1 << 20)));
        ImGui::Separator();
        const auto* names = world.registry.storage<nr::Name>();
        text(std::format("tick {}, {} entities, {} bodies", world.tick, names != nullptr ? names->size() : 0,
                         nr::physics::body_count(world)));
        ImGui::Checkbox("colliders", &panel.colliders);
        ImGui::SliderFloat("volume", &panel.volumes.master, 0.f, 1.f, "%.2f");
        ImGui::SliderFloat("effects", &panel.volumes.effects, 0.f, 1.f, "%.2f");
        ImGui::SliderFloat("music", &panel.volumes.music, 0.f, 1.f, "%.2f");
    }
    ImGui::End();
}

} // namespace game
