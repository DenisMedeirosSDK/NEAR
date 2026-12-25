#pragma once

// Reflected values to and from JSON. Supported: bool, integers, float, double, std::string, enums with
// NR_ENUM, Vec2/3/4, Quat (as [x, y, z, w]), std::vector, and structs with NR_REFLECT. Other types plug in
// by specializing nr::data::Codec<T> (sim does it for entity references).

#include "core/error.h"
#include "core/math.h"
#include "data/json.h"
#include "data/reflect.h"

#include <array>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace nr::data {

// What files refer to outside themselves. Implemented by the World; data only carries it. Entities are
// written as "door_01" instead of a number that means nothing outside the process.
class References {
public:
    // Empty when the handle names nothing.
    virtual std::string_view name_of_handle(uint32_t handle) const = 0;
    virtual std::optional<uint32_t> find_handle(std::string_view name) const = 0;
    // Error when the logical path names no file. Fine when there is no assets folder to look in.
    virtual Result<void> check_asset(std::string_view path) const = 0;

protected:
    ~References() = default;
};

// A constructor rather than an aggregate: GCC warns about omitted members in braced initializers.
struct ReadContext {
    ReadContext(std::string_view source_name, const References* known = nullptr)
        : source(source_name)
        , references(known) {}

    std::string_view source; // file name shown in errors
    const References* references;
};

struct WriteContext {
    const References* references = nullptr;
};

// "scene.json:12:5: message"
std::unexpected<Error> error_at(const ReadContext& context, json::Position at, std::string message);
std::unexpected<Error> expected(const ReadContext& context, const json::Value& got, std::string_view what);

// Extension point for types the list above does not cover:
//   static json::Value write(const T&, const WriteContext&);
//   static Result<void> read(const json::Value&, T&, const ReadContext&);
//   static bool equal(const T&, const T&);
template <class T>
struct Codec;

namespace detail {

template <class T>
struct VecTraits : std::false_type {};

template <glm::length_t L, class S, glm::qualifier Q>
struct VecTraits<glm::vec<L, S, Q>> : std::true_type {
    static constexpr int kSize = L;
};

template <class T>
struct VectorTraits : std::false_type {};

template <class T, class A>
struct VectorTraits<std::vector<T, A>> : std::true_type {
    using Item = T;
};

template <class T>
concept Integer = std::integral<T> && !std::same_as<T, bool>;

std::string accepted_fields(std::string_view type, const std::vector<std::string_view>& names);

} // namespace detail

template <class T>
bool equal(const T& a, const T& b);
// `base` does not take part in deduction, so write(value, nullptr, context) works.
template <class T>
json::Value write(const T& value, const std::type_identity_t<T>* base = nullptr,
                  const WriteContext& context = {});
template <class T>
Result<void> read(const json::Value& json, T& out, const ReadContext& context);

// ---------------------------------------------------------------------------------------------------------

// Floats compare by bits, so -0 and 0 differ and a NaN equals itself: "equal" means "writes the same".
template <class T>
bool equal(const T& a, const T& b) {
    if constexpr (std::floating_point<T>) {
        return std::bit_cast<std::conditional_t<sizeof(T) == 4, uint32_t, uint64_t>>(a) ==
               std::bit_cast<std::conditional_t<sizeof(T) == 4, uint32_t, uint64_t>>(b);
    } else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T> || std::same_as<T, std::string>) {
        return a == b;
    } else if constexpr (detail::VecTraits<T>::value) {
        for (int i = 0; i < detail::VecTraits<T>::kSize; ++i) {
            if (!data::equal(a[i], b[i])) {
                return false;
            }
        }
        return true;
    } else if constexpr (std::same_as<T, Quat>) {
        return data::equal(a.x, b.x) && data::equal(a.y, b.y) && data::equal(a.z, b.z) &&
               data::equal(a.w, b.w);
    } else if constexpr (detail::VectorTraits<T>::value) {
        if (a.size() != b.size()) {
            return false;
        }
        for (size_t i = 0; i < a.size(); ++i) {
            if (!data::equal(a[i], b[i])) {
                return false;
            }
        }
        return true;
    } else if constexpr (reflect::Reflected<T>) {
        bool same = true;
        reflect::for_each_field<T>(
            [&](const auto& field) { same = same && data::equal(a.*field.member, b.*field.member); });
        return same;
    } else {
        return Codec<T>::equal(a, b);
    }
}

// With a base, a struct writes only the fields that differ from it: defaults (base = T{}) or a prefab.
// Reading the result on top of the same base gives the value back, bit for bit.
template <class T>
json::Value write(const T& value, const std::type_identity_t<T>* base, const WriteContext& context) {
    if constexpr (std::same_as<T, bool>) {
        return json::Value::from_bool(value);
    } else if constexpr (detail::Integer<T>) {
        static_assert(sizeof(T) < 8 || std::is_signed_v<T>,
                      "uint64 does not fit a JSON integer; use a string");
        return json::Value::from_int(static_cast<int64_t>(value));
    } else if constexpr (std::same_as<T, float>) {
        return json::Value::from_float(value);
    } else if constexpr (std::same_as<T, double>) {
        return json::Value::from_double(value);
    } else if constexpr (std::same_as<T, std::string>) {
        return json::Value::from_string(value);
    } else if constexpr (reflect::ReflectedEnum<T>) {
        for (const auto& item : reflect::enum_info<T>().values) {
            if (item.value == value) {
                return json::Value::from_string(reflect::snake_case(item.name));
            }
        }
        return json::Value::from_int(static_cast<int64_t>(std::to_underlying(value)));
    } else if constexpr (detail::VecTraits<T>::value) {
        json::Value array = json::Value::array();
        for (int i = 0; i < detail::VecTraits<T>::kSize; ++i) {
            array.push(data::write(value[i], nullptr, context));
        }
        return array;
    } else if constexpr (std::same_as<T, Quat>) {
        json::Value array = json::Value::array();
        for (const float component : to_xyzw(value)) {
            array.push(json::Value::from_float(component));
        }
        return array;
    } else if constexpr (detail::VectorTraits<T>::value) {
        json::Value array = json::Value::array();
        for (const auto& item : value) {
            // Each item is read on top of a new one, so what is as in a new one may be left out too.
            if constexpr (reflect::Reflected<typename T::value_type>) {
                const typename T::value_type fresh{};
                array.push(data::write(item, base != nullptr ? &fresh : nullptr, context));
            } else {
                array.push(data::write(item, nullptr, context));
            }
        }
        return array;
    } else if constexpr (reflect::Reflected<T>) {
        json::Value object = json::Value::object();
        reflect::for_each_field<T>([&](const auto& field) {
            const auto& member = value.*field.member;
            if (base == nullptr) {
                object.add(std::string(field.name), data::write(member, nullptr, context));
            } else if (!data::equal(member, base->*field.member)) {
                object.add(std::string(field.name), data::write(member, &(base->*field.member), context));
            }
        });
        return object;
    } else {
        return Codec<T>::write(value, context);
    }
}

template <class T>
Result<void> read(const json::Value& json, T& out, const ReadContext& context) {
    using json::Type;
    if constexpr (std::same_as<T, bool>) {
        if (!json.is(Type::Bool)) {
            return expected(context, json, "true or false");
        }
        out = json.boolean;
    } else if constexpr (detail::Integer<T>) {
        if (!json.is(Type::Number) || !json.integer || !std::in_range<T>(json.whole)) {
            return expected(context, json,
                            std::format("an integer from {} to {}", std::numeric_limits<T>::min(),
                                        std::numeric_limits<T>::max()));
        }
        out = static_cast<T>(json.whole);
    } else if constexpr (std::floating_point<T>) {
        if (!json.is(Type::Number)) {
            return expected(context, json, "a number");
        }
        if (std::abs(json.number) > static_cast<double>(std::numeric_limits<T>::max())) {
            return error_at(context, json.at, std::format("{} is too large for a float", json.number));
        }
        out = static_cast<T>(json.number);
    } else if constexpr (std::same_as<T, std::string>) {
        if (!json.is(Type::String)) {
            return expected(context, json, "a string");
        }
        out = json.text;
    } else if constexpr (reflect::ReflectedEnum<T>) {
        constexpr auto kInfo = reflect::enum_info<T>();
        std::string accepted;
        bool found = false;
        for (const auto& item : kInfo.values) {
            const std::string name = reflect::snake_case(item.name);
            if (!found && json.is(Type::String) && json.text == name) {
                out = item.value;
                found = true;
            }
            accepted += accepted.empty() ? name : ", " + name;
        }
        if (!found && !json.is(Type::String)) {
            return expected(context, json, std::format("a {} name ({})", kInfo.name, accepted));
        }
        if (!found) {
            return error_at(context, json.at,
                            std::format("unknown {} '{}'; accepted: {}", kInfo.name, json.text, accepted));
        }
    } else if constexpr (detail::VecTraits<T>::value || std::same_as<T, Quat>) {
        constexpr size_t kSize = [] {
            if constexpr (std::same_as<T, Quat>) {
                return size_t{4};
            } else {
                return static_cast<size_t>(detail::VecTraits<T>::kSize);
            }
        }();
        if (!json.is(Type::Array) || json.items.size() != kSize) {
            return expected(
                context, json,
                std::format("an array of {} numbers{}", kSize, std::same_as<T, Quat> ? " [x, y, z, w]" : ""));
        }
        std::array<float, kSize> values{};
        for (size_t i = 0; i < kSize; ++i) {
            if (Result<void> item = data::read(json.items[i], values[i], context); !item) {
                return item;
            }
        }
        if constexpr (std::same_as<T, Quat>) {
            out = quat_from_xyzw(values[0], values[1], values[2], values[3]);
        } else {
            for (size_t i = 0; i < kSize; ++i) {
                out[static_cast<glm::length_t>(i)] = values[i];
            }
        }
    } else if constexpr (detail::VectorTraits<T>::value) {
        if (!json.is(Type::Array)) {
            return expected(context, json, "an array");
        }
        T items(json.items.size());
        for (size_t i = 0; i < items.size(); ++i) {
            if (Result<void> item = data::read(json.items[i], items[i], context); !item) {
                return item;
            }
        }
        out = std::move(items);
    } else if constexpr (reflect::Reflected<T>) {
        constexpr auto kInfo = reflect::info<T>();
        if (!json.is(Type::Object)) {
            return expected(context, json, std::format("an object ({})", kInfo.name));
        }
        for (const json::Member& member : json.members) {
            bool found = false;
            Result<void> result;
            reflect::for_each_field<T>([&](const auto& field) {
                if (!found && field.name == member.key) {
                    found = true;
                    result = data::read(member.value, out.*field.member, context);
                }
            });
            if (!found) {
                std::vector<std::string_view> names;
                reflect::for_each_field<T>([&](const auto& field) { names.push_back(field.name); });
                return error_at(context, member.at,
                                std::format("unknown field '{}' in {}", member.key,
                                            detail::accepted_fields(kInfo.name, names)));
            }
            if (!result) {
                return std::unexpected(
                    std::move(result).error().with(std::format("in {}.{}", kInfo.name, member.key)));
            }
        }
        // Rules across fields: `Result<void> nr_validate(const T&)` next to the type, found by ADL.
        if constexpr (requires { nr_validate(out); }) {
            if (const Result<void> valid = nr_validate(out); !valid) {
                return error_at(context, json.at,
                                std::format("invalid {}: {}", kInfo.name, valid.error().message));
            }
        }
    } else if (Result<void> read = Codec<T>::read(json, out, context); !read) {
        return read;
    }
    return {};
}

// Reads a whole value from text. Fields missing from the text keep the values `out` already has.
template <class T>
Result<void> read_text(std::string_view text, std::string_view source, T& out) {
    Result<json::Value> json = json::parse(text, source);
    if (!json) {
        return std::unexpected(std::move(json).error());
    }
    return data::read(*json, out, ReadContext{source});
}

} // namespace nr::data
