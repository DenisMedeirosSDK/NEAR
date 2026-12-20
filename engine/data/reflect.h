#pragma once

// Explicit reflection (docs/ARQUITETURA.md, section 4.7). Each type is described once, next to its
// definition, in the same namespace:
//
//   struct Health { float current = 100.f; float max = 100.f; };
//   NR_REFLECT(Health, current, max)
//
//   enum class Motion : uint8_t { Static, Dynamic, Kinematic };
//   NR_ENUM(Motion, Static, Dynamic, Kinematic)      // written as "static", "dynamic", "kinematic"
//
// The description feeds JSON, binary snapshots, dumps and, later, the editor and replication. When the
// compilers in use support C++26 reflection, only the inside of these macros changes.

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace nr::reflect {

template <class T, class M>
struct Field {
    using Type = M;
    std::string_view name;
    M T::* member;
};

template <class T, class... Fields>
struct TypeInfo {
    std::string_view name;
    std::tuple<Fields...> fields;
};

template <class E>
struct EnumValue {
    std::string_view name;
    E value;
};

template <class E, size_t N>
struct EnumInfo {
    std::string_view name;
    std::array<EnumValue<E>, N> values;
};

struct Begin {};

template <class T, class... Fields>
constexpr TypeInfo<T, Fields...> make_type(std::string_view name, Begin /*unused*/, Fields... fields) {
    return {name, {fields...}};
}

template <class E, class... Values>
constexpr EnumInfo<E, sizeof...(Values)> make_enum(std::string_view name, Begin /*unused*/,
                                                   Values... values) {
    return {name, {values...}};
}

// Found by argument-dependent lookup in the namespace of T, where NR_REFLECT put it.
template <class T>
concept Reflected = requires { nr_reflect(std::type_identity<T>{}); };

template <class E>
concept ReflectedEnum = std::is_enum_v<E> && requires { nr_enum(std::type_identity<E>{}); };

template <Reflected T>
constexpr auto info() {
    return nr_reflect(std::type_identity<T>{});
}

template <ReflectedEnum E>
constexpr auto enum_info() {
    return nr_enum(std::type_identity<E>{});
}

// f(field) for each field, in declaration order. field.name, field.member and decltype(field)::Type.
template <Reflected T, class F>
constexpr void for_each_field(F&& f) {
    std::apply([&](const auto&... field) { (f(field), ...); }, info<T>().fields);
}

// "LinearCast" -> "linear_cast". Enumerators are PascalCase in C++ and snake_case in files.
inline std::string snake_case(std::string_view name) {
    std::string out;
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c >= 'A' && c <= 'Z') {
            if (i > 0) {
                out += '_';
            }
            out += static_cast<char>(c - 'A' + 'a');
        } else {
            out += c;
        }
    }
    return out;
}

} // namespace nr::reflect

// Applies macro(arg, x) to each x of the list, up to 64 items. Needs a conforming preprocessor
// (/Zc:preprocessor on MSVC, set by near_options).
#define NR_PARENS ()
#define NR_EXPAND(...) NR_EXPAND3(NR_EXPAND3(NR_EXPAND3(NR_EXPAND3(__VA_ARGS__))))
#define NR_EXPAND3(...) NR_EXPAND2(NR_EXPAND2(NR_EXPAND2(NR_EXPAND2(__VA_ARGS__))))
#define NR_EXPAND2(...) NR_EXPAND1(NR_EXPAND1(NR_EXPAND1(NR_EXPAND1(__VA_ARGS__))))
#define NR_EXPAND1(...) __VA_ARGS__
#define NR_FOR_EACH(macro, arg, ...) __VA_OPT__(NR_EXPAND(NR_FOR_EACH_STEP(macro, arg, __VA_ARGS__)))
#define NR_FOR_EACH_STEP(macro, arg, first, ...)                                                             \
    macro(arg, first) __VA_OPT__(NR_FOR_EACH_AGAIN NR_PARENS(macro, arg, __VA_ARGS__))
#define NR_FOR_EACH_AGAIN() NR_FOR_EACH_STEP

// NOLINTBEGIN(bugprone-macro-parentheses): the arguments are a type and member names, not expressions.
#define NR_REFLECT_FIELD(Type, name)                                                                         \
    , ::nr::reflect::Field<Type, decltype(Type::name)> {                                                     \
        #name, &Type::name                                                                                   \
    }
#define NR_REFLECT(Type, ...)                                                                                \
    [[maybe_unused]] constexpr auto nr_reflect(std::type_identity<Type> /*unused*/) {                        \
        return ::nr::reflect::make_type<Type>(                                                               \
            #Type, ::nr::reflect::Begin {} NR_FOR_EACH(NR_REFLECT_FIELD, Type, __VA_ARGS__));                \
    }

#define NR_ENUM_VALUE(Type, name)                                                                            \
    , ::nr::reflect::EnumValue<Type> {                                                                       \
        #name, Type::name                                                                                    \
    }
#define NR_ENUM(Type, ...)                                                                                   \
    [[maybe_unused]] constexpr auto nr_enum(std::type_identity<Type> /*unused*/) {                           \
        return ::nr::reflect::make_enum<Type>(                                                               \
            #Type, ::nr::reflect::Begin {} NR_FOR_EACH(NR_ENUM_VALUE, Type, __VA_ARGS__));                   \
    }
// NOLINTEND(bugprone-macro-parentheses)
