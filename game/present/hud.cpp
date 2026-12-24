#include "game/present/hud.h"

#include "game/sim/components.h"
#include "game/sim/match.h"
#include "game/sim/players.h"
#include "sim/components.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <cstdint>
#include <format>
#include <string>
#include <vector>

namespace game {

namespace {

constexpr ImU32 kWhite = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kShade = IM_COL32(0, 0, 0, 150);
constexpr ImU32 kGold = IM_COL32(255, 205, 60, 255);

struct Area {
    ImVec2 from;
    ImVec2 size;
};

ImFont* big_font() {
    return ImGui::GetIO().Fonts->Fonts.back();
}

ImVec2 measure(float size, const std::string& line) {
    return big_font()->CalcTextSizeA(size, 1e6f, 0.f, line.data(), line.data() + line.size());
}

void write(ImVec2 at, float size, ImU32 color, const std::string& line) {
    ImDrawList& list = *ImGui::GetBackgroundDrawList();
    const float drop = std::max(1.f, size / 16.f);
    list.AddText(big_font(), size, {at.x + drop, at.y + drop}, kShade, line.data(),
                 line.data() + line.size());
    list.AddText(big_font(), size, at, color, line.data(), line.data() + line.size());
}

// Centered in the area, with its middle at this fraction of the height. Shrinks to fit the width.
void write_centered(const Area& area, float height, float size, ImU32 color, const std::string& line) {
    const float width = measure(size, line).x;
    size *= std::min(1.f, 0.94f * area.size.x / std::max(width, 1.f));
    const ImVec2 taken = measure(size, line);
    write({area.from.x + (area.size.x - taken.x) / 2.f, area.from.y + area.size.y * height - taken.y / 2.f},
          size, color, line);
}

ImU32 color_of(const nr::World& world, nr::Entity player) {
    const auto* visual = world.registry.try_get<nr::Visual>(player);
    if (visual == nullptr) {
        return kWhite;
    }
    return ImGui::ColorConvertFloat4ToU32({visual->color.x, visual->color.y, visual->color.z, 1.f});
}

std::string clock(const Match& match) {
    const auto rate = static_cast<int32_t>(nr::kTickRate);
    const int32_t left = std::max(0, match.time_limit_s * rate - match.ticks);
    const int32_t seconds = (left + rate - 1) / rate;
    return std::format("{}:{:02}", seconds / 60, seconds % 60);
}

// One box for each player, in its color; bigger for whoever looks at it, and a crown on who has it.
void draw_points(const nr::World& world, const Area& area, float unit, uint8_t own_slot) {
    struct Box {
        nr::Entity player = nr::kNoEntity;
        ImVec2 size;
        bool own = false;
    };

    std::vector<Box> boxes;
    boxes.reserve(nr::kMaxPlayers);
    const float gap = unit * 0.4f;
    float width = -gap;
    for (const nr::Entity player : players_by_slot(world)) {
        if (player == nr::kNoEntity) {
            continue;
        }
        const bool own = world.registry.get<PlayerControlled>(player).slot == own_slot;
        const float side = unit * (own ? 1.7f : 1.2f);
        boxes.push_back({.player = player, .size = {side * 1.25f, side}, .own = own});
        width += boxes.back().size.x + gap;
    }
    ImDrawList& list = *ImGui::GetBackgroundDrawList();
    float x = area.from.x + (area.size.x - width) / 2.f;
    const float top = area.from.y + unit * 2.7f;
    for (const Box& box : boxes) {
        const ImVec2 from{x, top};
        const ImVec2 to{x + box.size.x, top + box.size.y};
        list.AddRectFilled(from, to, color_of(world, box.player), unit * 0.2f);
        list.AddRect(from, to, box.own ? kWhite : kShade, unit * 0.2f, unit * 0.1f);
        const auto* score = world.registry.try_get<Score>(box.player);
        const std::string points = std::format("{}", score != nullptr ? score->points : 0);
        const float size = box.size.y * 0.8f;
        const ImVec2 taken = measure(size, points);
        write({x + (box.size.x - taken.x) / 2.f, top + (box.size.y - taken.y) / 2.f}, size, kWhite, points);
        if (has_crown(world, box.player)) {
            const float w = unit * 0.9f;
            const float left = x + (box.size.x - w) / 2.f;
            const float base = top - unit * 0.12f;
            const float peak = base - unit * 0.55f;
            for (int i = 0; i < 3; ++i) {
                const float at = left + w * static_cast<float>(i) / 3.f;
                list.AddTriangleFilled({at, base}, {at + w / 6.f, peak}, {at + w / 3.f, base}, kGold);
            }
        }
        x += box.size.x + gap;
    }
}

// The big line in the middle and the small one under it, for one player.
void draw_message(const nr::World& world, const Match& match, const Area& area, float unit,
                  nr::Entity player) {
    const auto rate = static_cast<int32_t>(nr::kTickRate);
    switch (match.state) {
    case MatchState::Waiting:
        if (std::popcount(world.players.active) >= 2) {
            write_centered(area, 0.88f, unit * 1.1f, kWhite, "Enter ou Start: começar a partida");
        } else {
            write_centered(area, 0.88f, unit * 1.1f, kWhite, "Treino livre: espere mais um jogador");
        }
        break;
    case MatchState::Countdown:
        write_centered(area, 0.38f, unit * 5.f, kWhite,
                       std::format("{}", (match.countdown_s * rate - match.ticks + rate - 1) / rate));
        break;
    case MatchState::Finished: {
        if (match.winner == player) {
            write_centered(area, 0.38f, unit * 2.6f, kGold, "Você venceu!");
        } else if (const auto* winner = world.registry.try_get<PlayerControlled>(match.winner)) {
            write_centered(area, 0.38f, unit * 2.2f, color_of(world, match.winner),
                           std::format("Jogador {} venceu", winner->slot + 1));
        }
        if (match.ticks > match.result_s * rate) {
            write_centered(area, 0.88f, unit * 1.1f, kWhite, "Aperte um botão para jogar de novo");
        }
        return;
    }
    case MatchState::Playing:
        if (match.ticks < rate) {
            write_centered(area, 0.38f, unit * 3.f, kGold, "Pegue a coroa!");
        }
        break;
    }
    const auto* controlled = world.registry.try_get<PlayerControlled>(player);
    if (controlled != nullptr && controlled->respawn_wait > 0) {
        write_centered(area, 0.5f, unit * 1.6f, kWhite,
                       std::format("Voltando em {}", (controlled->respawn_wait + rate - 1) / rate));
    }
}

} // namespace

void draw_hud(const nr::World& world, std::span<const nr::render::View> views, nr::platform::Extent size) {
    const Match* match = find_match(world);
    if (match == nullptr) {
        return;
    }
    const ImVec2 screen{static_cast<float>(size.width), static_cast<float>(size.height)};
    if (views.empty()) {
        const Area area{.from = {0.f, 0.f}, .size = screen};
        write_centered(area, 0.2f, screen.y * 0.14f, kGold, "COROA");
        write_centered(area, 0.88f, screen.y * 0.045f, kWhite, "Aperte um botão para entrar");
        return;
    }
    const std::array<nr::Entity, nr::kMaxPlayers> players = players_by_slot(world);
    for (const nr::render::View& view : views) {
        const Area area{.from = {view.rect.x * screen.x, view.rect.y * screen.y},
                        .size = {view.rect.width * screen.x, view.rect.height * screen.y}};
        // Everything is this big, so that the quarters of 4 players look like the whole screen of one.
        const float unit = std::max(8.f, std::min(area.size.y, area.size.x) * 0.045f);
        if (match->state == MatchState::Playing) {
            write_centered(area, unit * 1.1f / area.size.y, unit * 1.2f, kWhite, clock(*match));
        }
        draw_points(world, area, unit, view.slot);
        draw_message(world, *match, area, unit, players[view.slot]);
    }
}

void draw_notice(const std::string& line, nr::platform::Extent size) {
    const Area area{.from = {0.f, 0.f},
                    .size = {static_cast<float>(size.width), static_cast<float>(size.height)}};
    write_centered(area, 0.96f, std::max(14.f, area.size.y * 0.03f), kGold, line);
}

void draw_problem(const std::string& text, nr::platform::Extent size) {
    const float width = static_cast<float>(size.width);
    const float letters = std::max(13.f, static_cast<float>(size.height) * 0.022f);
    const float margin = letters;
    ImFont* font = ImGui::GetIO().Fonts->Fonts.front();
    const char* end = text.data() + text.size();
    const float wrap = width - 2.f * margin;
    const float height = font->CalcTextSizeA(letters, FLT_MAX, wrap, text.data(), end).y;
    const float top = static_cast<float>(size.height) - height - 2.f * margin;
    ImDrawList& list = *ImGui::GetForegroundDrawList();
    list.AddRectFilled({0.f, top}, {width, static_cast<float>(size.height)}, IM_COL32(70, 10, 10, 230));
    list.AddText(font, letters, {margin, top + margin}, kWhite, text.data(), end, wrap);
}

} // namespace game
