#pragma once

// What a field is, for whoever edits it without knowing its type: the editor's inspector. The value itself
// goes in and out as JSON (data/serialize.h). Types of a Codec say theirs with `static constexpr Kind kKind`.

#include "core/math.h"
#include "data/reflect.h"
#include "data/serialize.h"

#include <concepts>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace nr::data {

enum class Kind : uint8_t {
    Bool,
    Integer,
    Number,
    Text,
    Choice,   // one of `choices`
    Vector,   // `size` numbers
    Color,    // three numbers, sRGB, 0..1: a Vec3 named "color" or "..._color"
    Rotation, // a quaternion, [x, y, z, w]
    Asset,    // path of a file, or empty
    Entity,   // name of another entity, or null
    Other     // only as JSON
};

struct FieldType {
    std::string name;
    Kind kind = Kind::Other;
    std::vector<std::string> choices; // as they are in files
    int size = 0;
};

template <class T>
FieldType describe_field(std::string_view name) {
    FieldType field{.name = std::string(name)};
    if constexpr (requires { Codec<T>::kKind; }) {
        field.kind = Codec<T>::kKind;
    } else if constexpr (std::same_as<T, bool>) {
        field.kind = Kind::Bool;
    } else if constexpr (std::integral<T>) {
        field.kind = Kind::Integer;
    } else if constexpr (std::floating_point<T>) {
        field.kind = Kind::Number;
    } else if constexpr (std::same_as<T, std::string>) {
        field.kind = Kind::Text;
    } else if constexpr (reflect::ReflectedEnum<T>) {
        field.kind = Kind::Choice;
        for (const auto& item : reflect::enum_info<T>().values) {
            field.choices.push_back(reflect::snake_case(item.name));
        }
    } else if constexpr (std::same_as<T, Quat>) {
        field.kind = Kind::Rotation;
        field.size = 4;
    } else if constexpr (detail::VecTraits<T>::value) {
        field.size = detail::VecTraits<T>::kSize;
        field.kind =
            field.size == 3 && (name == "color" || name.ends_with("_color")) ? Kind::Color : Kind::Vector;
    }
    return field;
}

template <reflect::Reflected T>
std::vector<FieldType> describe() {
    std::vector<FieldType> fields;
    reflect::for_each_field<T>([&](const auto& field) {
        fields.push_back(describe_field<typename std::decay_t<decltype(field)>::Type>(field.name));
    });
    return fields;
}

} // namespace nr::data
