#pragma once

// The components of one entity, field by field. It knows the kinds of fields and no component: a new one
// appears here by being in the game's schema.

#include "core/math.h"
#include "data/describe.h"
#include "data/json.h"
#include "editor/document.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nr::editor {

class Inspector {
public:
    // Inside a window of ImGui. Changes go straight to the document, which may refuse them; the reason stays
    // under the field.
    // The answer is the name of the entity, which may be a new one.
    std::string draw(Document& document, const std::string& entity);

    // Why the last value was not accepted, or empty.
    std::string_view refusal() const { return refused_ == Place{} ? std::string_view() : reason_; }

private:
    struct Place {
        std::string entity;
        std::string component;
        std::string field;

        bool operator==(const Place&) const = default;
    };

    // The new value, when the person changed it.
    std::optional<json::Value> edit(const data::FieldType& field, const json::Value& value,
                                    const Document& document);
    std::optional<json::Value> edit_rotation(const json::Value& value);
    std::optional<json::Value> choose_asset(const data::FieldType& field, const json::Value& value,
                                            const Document& document);
    std::optional<json::Value> choose_entity(const json::Value& value, const Document& document);
    void draw_component(Document& document, const std::string& entity, const ComponentType& type);
    std::string draw_name(Document& document, const std::string& entity);
    void draw_new_component(Document& document, const std::string& entity);
    void draw_refusal(const Place& place) const;
    void keep(const Place& place, const Result<void>& done);
    void apply(Document& document, const Place& place, json::Value value);

    Place last_;               // what was changed last
    Gesture gesture_ = kAlone; // of the drag, or of the typing, that is going on
    bool active_ = false;      // whether one was, at the end of the last frame
    Place refused_;            // where a value was not accepted
    std::string reason_;
    // The angles as they were typed: many of them are the same rotation, and the field must not jump to
    // others while it is dragged.
    Vec3 degrees_{0.f};
    std::array<float, 4> degrees_of_{};
    std::vector<std::string> files_; // of the open list
    std::array<char, 64> filter_{};
    std::string named_; // whose name is in the field
    std::array<char, 128> name_{};
};

} // namespace nr::editor
