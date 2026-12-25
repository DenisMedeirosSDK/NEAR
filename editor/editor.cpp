#include "editor/editor.h"

#include "game/present/color.h"
#include "game/sim/components.h"
#include "sim/components.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <format>
#include <utility>

namespace nr::editor {

namespace {

using input::Key;

constexpr float kListWidth = 250.f;
constexpr float kStatusHeight = 26.f;
constexpr float kMetersPerSecond = 8.f;
constexpr float kFaster = 4.f; // with Shift
constexpr float kMetersPerWheelStep = 1.5f;
constexpr Vec3 kSelectedColor{1.f, 0.35f, 0.02f};
constexpr float kTooNear = 1.f; // meters; from the inside, a mark is only lines across the picture
constexpr Vec3 kMark{0.18f};    // half of the size of the mark of what is not drawn

constexpr ImGuiWindowFlags kFixed = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                    ImGuiWindowFlags_NoBringToFrontOnFocus;

void text(std::string_view line) {
    ImGui::TextUnformatted(line.data(), line.data() + line.size());
}

bool held(const input::Keyboard& keyboard, Key key) {
    return keyboard.held.test(static_cast<size_t>(key));
}

bool pressed(const input::Keyboard& keyboard, Key key) {
    return keyboard.pressed.test(static_cast<size_t>(key));
}

// Names are plain ASCII almost always, and the others still match when typed as they are.
bool contains(std::string_view name, std::string_view part) {
    const auto lower = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };
    return !std::ranges::search(name, part, {}, lower, lower).empty() || part.empty();
}

// What a mark is of, by its color.
Vec3 mark_color(const World& world, Entity entity) {
    if (const auto* light = world.registry.try_get<Light>(entity)) {
        return game::to_linear(light->color);
    }
    if (world.registry.all_of<Viewpoint>(entity)) {
        return {0.1f, 0.4f, 1.f};
    }
    if (const auto* start = world.registry.try_get<game::PlayerStart>(entity)) {
        return game::to_linear(start->color);
    }
    return Vec3(0.6f);
}

} // namespace

Editor::Editor(Document document, render::Renderer& renderer, game::Folders folders)
    : document_(std::move(document))
    , renderer_(renderer)
    , extractor_(game::loader_for(renderer), std::move(folders)) {}

Result<std::unique_ptr<Editor>> Editor::create(Document document, render::Renderer& renderer,
                                               game::Folders folders) {
    std::unique_ptr<Editor> editor(new Editor(std::move(document), renderer, std::move(folders)));
    if (Result<void> captured = editor->capture(); !captured) {
        return std::unexpected(std::move(captured).error());
    }
    const Result<render::Camera> camera = editor->extractor_.camera();
    if (!camera) {
        return std::unexpected(camera.error());
    }
    editor->camera_ = FlyCamera::from(*camera);
    return editor;
}

Result<void> Editor::capture() {
    if (captured_ == document_.revision()) {
        return {};
    }
    const World& world = document_.world();
    extractor_.restart();
    if (Result<void> captured = extractor_.capture(world); !captured) {
        return captured;
    }
    captured_ = document_.revision();
    targets_.clear();
    for (const auto [entity, name] : world.registry.view<Name>().each()) {
        Target target{.name = name.value};
        if (const std::optional<game::Box> box = extractor_.box(entity)) {
            target.box = *box;
        } else {
            target.drawn = false;
            target.color = mark_color(world, entity);
            // An entity without a place, such as the match, is only in the list.
            const auto* transform = world.registry.try_get<Transform>(entity);
            if (transform != nullptr) {
                target.box = {.to_world = glm::translate(Mat4(1.f), transform->position) *
                                          glm::mat4_cast(transform->rotation),
                              .low = -kMark,
                              .high = kMark};
            }
        }
        targets_.push_back(std::move(target));
    }
    std::ranges::sort(targets_, {}, &Target::name);
    return {};
}

Result<void> Editor::select(std::string_view entity) {
    if (!entity.empty() && document_.world().find(entity) == kNoEntity) {
        return fail("{}: there is no entity '{}'", document_.path(), entity);
    }
    reveal_ = selected_ != entity;
    selected_ = entity;
    return {};
}

void Editor::look_at_selected() {
    const auto target = std::ranges::find(targets_, selected_, &Target::name);
    if (target != targets_.end() && target->box.low != target->box.high) {
        camera_.look_at(target->box);
    }
}

const Editor::Target* Editor::under(const platform::Mouse& mouse, platform::Extent size) const {
    const std::optional<Ray> ray = ray_through(frame_.views.front(), size, {mouse.x, mouse.y});
    if (!ray) {
        return nullptr;
    }
    const Target* nearest = nullptr;
    float distance = 0.f;
    for (const Target& target : targets_) {
        if (target.box.low == target.box.high) {
            continue; // it has no place
        }
        const std::optional<float> at = enters(*ray, target.box);
        if (at && (nearest == nullptr || *at < distance)) {
            nearest = &target;
            distance = *at;
        }
    }
    return nearest;
}

void Editor::fly(const Input& input) {
    const float meters =
        kMetersPerSecond * input.seconds * (held(input.keyboard, Key::LeftShift) ? kFaster : 1.f);
    const auto axis = [&](Key more, Key less) {
        return (held(input.keyboard, more) ? meters : 0.f) - (held(input.keyboard, less) ? meters : 0.f);
    };
    camera_.turn(input.keyboard.mouse_motion);
    camera_.move({axis(Key::D, Key::A), axis(Key::E, Key::Q), axis(Key::W, Key::S)});
}

void Editor::draw_entities(float height) {
    ImGui::SetNextWindowPos({0.f, 0.f});
    ImGui::SetNextWindowSize({kListWidth, height});
    if (ImGui::Begin("Entidades", nullptr, kFixed)) {
        ImGui::SetNextItemWidth(-1.f);
        ImGui::InputTextWithHint("##filter", "filtrar por nome", filter_.data(), filter_.size());
        ImGui::BeginChild("list");
        for (const Target& target : targets_) {
            if (!contains(target.name, filter_.data())) {
                continue;
            }
            const bool chosen = target.name == selected_;
            if (ImGui::Selectable(target.name.c_str(), chosen, ImGuiSelectableFlags_AllowDoubleClick)) {
                selected_ = target.name;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    look_at_selected();
                }
            }
            if (chosen && reveal_) {
                ImGui::SetScrollHereY();
                reveal_ = false;
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void Editor::draw_status(const platform::Extent& size) {
    ImGui::SetNextWindowPos({0.f, static_cast<float>(size.height) - kStatusHeight});
    ImGui::SetNextWindowSize({static_cast<float>(size.width), kStatusHeight});
    if (ImGui::Begin("##status", nullptr, kFixed | ImGuiWindowFlags_NoTitleBar)) {
        text(std::format("{}   |   {} entidades   |   botão direito: olhar e voar (WASD, Q, E, Shift)   "
                         "F: ir à seleção",
                         document_.path(), targets_.size()));
    }
    ImGui::End();
}

void Editor::draw_marks() {
    frame_.lines.clear();
    for (const Target& target : targets_) {
        if (target.box.low == target.box.high) {
            continue;
        }
        if (target.name == selected_) {
            add_edges(target.box, kSelectedColor, frame_.lines);
        } else if (!target.drawn &&
                   glm::distance(Vec3(target.box.to_world[3]), camera_.position) > kTooNear) {
            add_edges(target.box, target.color, frame_.lines);
        }
    }
}

Result<void> Editor::update(const Input& input) {
    if (Result<void> captured = capture(); !captured) {
        return captured;
    }
    // The scene is seen in what the panels leave free.
    const auto width = static_cast<float>(input.size.width);
    const auto height = static_cast<float>(input.size.height);
    const float left = std::min(kListWidth, width * 0.5f) / width;
    const float bottom = std::min(kStatusHeight, height * 0.5f) / height;
    frame_.views = {{.camera = camera_.camera(),
                     .rect = {.x = left, .y = 0.f, .width = 1.f - left, .height = 1.f - bottom}}};

    renderer_.begin_ui(input.mouse, input.size, input.seconds, input.typing);
    draw_entities(height - kStatusHeight);
    draw_status(input.size);
    const render::UiWants wants = renderer_.ui_wants();

    if (input.mouse.left && !was_left_ && !wants.mouse && !flying_) {
        const Target* target = under(input.mouse, input.size);
        if (Result<void> chosen = select(target != nullptr ? target->name : std::string()); !chosen) {
            return chosen;
        }
    }
    // Starting over a panel does not fly, and crossing one while flying does not stop it.
    flying_ = input.mouse.right && (flying_ || (!was_right_ && !wants.mouse));
    was_left_ = input.mouse.left;
    was_right_ = input.mouse.right;
    if (flying_) {
        fly(input);
    } else if (!wants.text && pressed(input.keyboard, Key::F)) {
        look_at_selected();
    }
    if (!wants.mouse) {
        camera_.move({0.f, 0.f, input.mouse.wheel * kMetersPerWheelStep});
    }

    frame_.views.front().camera = camera_.camera();
    frame_.quality = extractor_.quality(1);
    extractor_.extract(1.f, frame_);
    draw_marks();
    return {};
}

} // namespace nr::editor
