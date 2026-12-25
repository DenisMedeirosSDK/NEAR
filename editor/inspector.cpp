#include "editor/inspector.h"

#include "data/serialize.h"
#include "sim/components.h"

#include <imgui.h>

#include <algorithm>
#include <format>
#include <limits>
#include <utility>

namespace nr::editor {

namespace {

using data::FieldType;
using data::Kind;
using json::Value;

constexpr float kLabelWidth = 130.f;
constexpr float kResetWidth = 22.f;
constexpr float kPerPixel = 0.02f; // how much a number changes when it is dragged
constexpr ImVec4 kInherited{0.62f, 0.62f, 0.62f, 1.f};
constexpr ImVec4 kRefused{1.f, 0.55f, 0.45f, 1.f};

void text(std::string_view line) {
    ImGui::TextUnformatted(line.data(), line.data() + line.size());
}

// Empties the filter when the list opens, and gives it the keyboard.
void draw_filter(std::array<char, 64>& filter) {
    if (ImGui::IsWindowAppearing()) {
        filter.fill('\0');
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##filter", "filtrar", filter.data(), filter.size());
}

std::optional<Value> edit_vector(const FieldType& field, const Value& value) {
    std::array<float, 4> numbers{};
    for (size_t i = 0; i < value.items.size() && i < numbers.size(); ++i) {
        numbers[i] = static_cast<float>(value.items[i].number);
    }
    const bool changed = field.kind == Kind::Color
                             ? ImGui::ColorEdit3("##value", numbers.data(), ImGuiColorEditFlags_Float)
                             : ImGui::DragScalarN("##value", ImGuiDataType_Float, numbers.data(), field.size,
                                                  kPerPixel, nullptr, nullptr, "%.6g");
    if (!changed) {
        return std::nullopt;
    }
    Value array = Value::array();
    for (int i = 0; i < field.size; ++i) {
        array.push(Value::from_float(numbers[static_cast<size_t>(i)]));
    }
    return array;
}

std::optional<Value> choose(const FieldType& field, const Value& value) {
    std::optional<Value> chosen;
    if (ImGui::BeginCombo("##value", value.text.c_str())) {
        for (const std::string& choice : field.choices) {
            if (ImGui::Selectable(choice.c_str(), choice == value.text)) {
                chosen = Value::from_string(choice);
            }
        }
        ImGui::EndCombo();
    }
    return chosen;
}

} // namespace

std::optional<Value> Inspector::edit_rotation(const Value& value) {
    Quat rotation;
    if (value.items.size() != 4 || !data::read(value, rotation, data::ReadContext("rotation"))) {
        return std::nullopt;
    }
    if (degrees_of_ != to_xyzw(rotation)) {
        const Vec3 angles = glm::eulerAngles(rotation);
        // Plus zero, because -0 would be shown as such.
        degrees_ = Vec3{rad_to_deg(angles.x), rad_to_deg(angles.y), rad_to_deg(angles.z)} + 0.f;
        degrees_of_ = to_xyzw(rotation);
    }
    if (!ImGui::DragFloat3("##value", &degrees_.x, 0.5f, 0.f, 0.f, "%.5g°")) {
        return std::nullopt;
    }
    const Quat turned{Vec3{deg_to_rad(degrees_.x), deg_to_rad(degrees_.y), deg_to_rad(degrees_.z)}};
    degrees_of_ = to_xyzw(turned);
    return data::write(turned);
}

std::optional<Value> Inspector::choose_asset(const FieldType& field, const Value& value,
                                             const Document& document) {
    std::optional<Value> chosen;
    if (ImGui::BeginCombo("##value", value.text.empty() ? "(nenhum)" : value.text.c_str())) {
        if (ImGui::IsWindowAppearing()) {
            files_ = document.files_for(field.name);
        }
        draw_filter(filter_);
        if (ImGui::Selectable("(nenhum)", value.text.empty())) {
            chosen = Value::from_string("");
        }
        for (const std::string& file : files_) {
            if (file.contains(filter_.data()) && ImGui::Selectable(file.c_str(), file == value.text)) {
                chosen = Value::from_string(file);
            }
        }
        ImGui::EndCombo();
    }
    return chosen;
}

std::optional<Value> Inspector::choose_entity(const Value& value, const Document& document) {
    std::optional<Value> chosen;
    const bool empty = !value.is(json::Type::String);
    if (ImGui::BeginCombo("##value", empty ? "(nenhuma)" : value.text.c_str())) {
        draw_filter(filter_);
        if (ImGui::Selectable("(nenhuma)", empty)) {
            chosen = Value::null();
        }
        for (const json::Member& entity : document.scene().find("entities")->members) {
            if (entity.key.contains(filter_.data()) &&
                ImGui::Selectable(entity.key.c_str(), !empty && entity.key == value.text)) {
                chosen = Value::from_string(entity.key);
            }
        }
        ImGui::EndCombo();
    }
    return chosen;
}

std::optional<Value> Inspector::edit(const FieldType& field, const Value& value, const Document& document) {
    switch (field.kind) {
    case Kind::Bool: {
        bool on = value.boolean;
        return ImGui::Checkbox("##value", &on) ? std::optional(Value::from_bool(on)) : std::nullopt;
    }
    case Kind::Integer: {
        int64_t whole = value.whole;
        return ImGui::DragScalar("##value", ImGuiDataType_S64, &whole, 0.2f)
                   ? std::optional(Value::from_int(whole))
                   : std::nullopt;
    }
    case Kind::Number: {
        auto number = static_cast<float>(value.number);
        return ImGui::DragFloat("##value", &number, kPerPixel, 0.f, 0.f, "%.6g")
                   ? std::optional(Value::from_float(number))
                   : std::nullopt;
    }
    case Kind::Text: {
        std::array<char, 256> typed{};
        value.text.copy(typed.data(), typed.size() - 1);
        return ImGui::InputText("##value", typed.data(), typed.size(), ImGuiInputTextFlags_EnterReturnsTrue)
                   ? std::optional(Value::from_string(typed.data()))
                   : std::nullopt;
    }
    case Kind::Choice:
        return choose(field, value);
    case Kind::Vector:
    case Kind::Color:
        return edit_vector(field, value);
    case Kind::Rotation:
        return edit_rotation(value);
    case Kind::Asset:
        return choose_asset(field, value, document);
    case Kind::Entity:
        return choose_entity(value, document);
    case Kind::Other:
        break;
    }
    text(json::write(value, json::Style::Compact));
    return std::nullopt;
}

void Inspector::apply(Document& document, const Place& place, Value value) {
    if (place != last_) {
        gesture_ = document.new_gesture();
        last_ = place;
    }
    keep(place, document.set(place.entity, place.component, place.field, std::move(value), gesture_));
}

void Inspector::keep(const Place& place, const Result<void>& done) {
    refused_ = done ? Place{} : place;
    reason_ = done ? std::string() : done.error().message;
}

void Inspector::draw_refusal(const Place& place) const {
    if (place == refused_ && !reason_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kRefused);
        ImGui::PushTextWrapPos(0.f);
        text(reason_);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
}

void Inspector::draw_component(Document& document, const std::string& entity, const ComponentType& type) {
    const Value* components = document.scene().find("entities")->find(entity);
    const Value* here = components->find(type.name);
    ImGui::PushID(type.name.c_str());
    bool stays = true;
    const bool open = ImGui::CollapsingHeader(
        std::format("{}{}###header", type.name, here == nullptr ? "  (do prefab)" : "").c_str(), &stays,
        ImGuiTreeNodeFlags_DefaultOpen);
    draw_refusal({.entity = entity, .component = type.name, .field = {}});
    const World& world = document.world();
    const Value values =
        type.write(world.registry, world.find(entity), data::WriteContext{.references = &world});
    // The document is another one after a change, and what was read of it is gone: only one in each frame.
    std::optional<std::pair<Place, Value>> change;
    std::optional<Place> reset;
    if (open && ImGui::BeginTable("fields", 3)) {
        ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed, kLabelWidth);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("reset", ImGuiTableColumnFlags_WidthFixed, kResetWidth);
        for (const FieldType& field : type.fields) {
            const Value* value = values.find(field.name);
            const bool said = here != nullptr && here->find(field.name) != nullptr;
            const Place place{.entity = entity, .component = type.name, .field = field.name};
            ImGui::PushID(field.name.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::PushStyleColor(ImGuiCol_Text, said ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : kInherited);
            text(field.name);
            ImGui::PopStyleColor();
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-1.f);
            if (std::optional<Value> edited = edit(field, *value, document)) {
                change.emplace(place, std::move(*edited));
            }
            draw_refusal(place);
            ImGui::TableNextColumn();
            if (said) {
                if (ImGui::Button("x")) {
                    reset = place;
                }
                ImGui::SetItemTooltip("%s", document.from_prefab(entity, type.name)
                                                ? "voltar ao valor do prefab"
                                                : "voltar ao valor padrão");
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
    if (change) {
        apply(document, change->first, std::move(change->second));
    } else if (reset) {
        keep(*reset, document.reset(reset->entity, reset->component, reset->field));
    } else if (!stays) {
        const Place place{.entity = entity, .component = type.name, .field = {}};
        keep(place, document.remove_component(entity, type.name));
    }
}

std::string Inspector::draw_name(Document& document, const std::string& entity) {
    if (named_ != entity) {
        named_ = entity;
        name_.fill('\0');
        entity.copy(name_.data(), name_.size() - 1);
    }
    ImGui::SetNextItemWidth(-1.f);
    const bool entered =
        ImGui::InputText("##name", name_.data(), name_.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SetItemTooltip("Enter muda o nome, também em quem cita a entidade");
    const Place place{.entity = entity, .component = {}, .field = "name"};
    std::string now = entity;
    if (entered) {
        const std::string wanted(name_.data());
        const Result<void> done = document.rename(entity, wanted);
        keep(place, done);
        if (done) {
            now = wanted;
        }
    } else if (ImGui::IsItemDeactivated()) {
        named_.clear(); // given up: the name comes back
    }
    draw_refusal(place);
    return now;
}

void Inspector::draw_new_component(Document& document, const std::string& entity) {
    const Place place{.entity = entity, .component = {}, .field = "component"};
    std::string_view chosen;
    ImGui::Spacing();
    ImGui::SetNextItemWidth(-1.f);
    if (ImGui::BeginCombo("##component", "Pôr componente")) {
        draw_filter(filter_);
        const World& world = document.world();
        for (const ComponentType& type : document.components().types()) {
            if (!type.has(world.registry, world.find(entity)) && type.name.contains(filter_.data()) &&
                ImGui::Selectable(type.name.c_str())) {
                chosen = type.name;
            }
        }
        ImGui::EndCombo();
    }
    if (!chosen.empty()) {
        keep(place, document.add_component(entity, chosen));
    }
    draw_refusal(place);
}

std::string Inspector::draw(Document& document, const std::string& entity) {
    // Between two drags of the same field there is a moment with nothing active.
    if (!active_) {
        gesture_ = document.new_gesture();
    }
    std::string now = draw_name(document, entity);
    const Value* components = document.scene().find("entities")->find(now);
    if (const Value* prefab = components->find("prefab")) {
        ImGui::PushStyleColor(ImGuiCol_Text, kInherited);
        text(prefab->text);
        ImGui::PopStyleColor();
    }
    ImGui::Separator();
    for (const ComponentType& type : document.components().types()) {
        const World& world = document.world();
        if (type.has(world.registry, world.find(now))) {
            draw_component(document, now, type);
        }
    }
    draw_new_component(document, now);
    active_ = ImGui::IsAnyItemActive();
    return now;
}

} // namespace nr::editor
