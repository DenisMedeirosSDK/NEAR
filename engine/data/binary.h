#pragma once

// Reflected values to and from bytes, for snapshots and state hashes. Little-endian, no padding, fixed field
// order: the same state always gives the same bytes, so hashing them is meaningful. Only valid for the same
// build: layout() describes the format so a mismatch is detected instead of misread.

#include "core/math.h"
#include "data/reflect.h"
#include "data/serialize.h"

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace nr::data {

static_assert(std::endian::native == std::endian::little, "snapshots assume a little-endian machine");

class BinaryWriter {
public:
    std::vector<std::byte> bytes;

    void raw(const void* data, size_t size) {
        const auto* first = static_cast<const std::byte*>(data);
        bytes.insert(bytes.end(), first, first + size);
    }

    template <class T>
        requires std::is_arithmetic_v<T> || std::is_enum_v<T>
    void pod(T value) {
        raw(&value, sizeof(value));
    }

    void string(std::string_view text) {
        pod(static_cast<uint32_t>(text.size()));
        raw(text.data(), text.size());
    }
};

// Reading past the end sets failed() and yields zeros; check failed() once at the end.
class BinaryReader {
public:
    explicit BinaryReader(std::span<const std::byte> bytes)
        : bytes_(bytes) {}

    bool raw(void* out, size_t size) {
        if (failed_ || size > bytes_.size() - pos_) {
            failed_ = true;
            if (size > 0) {
                std::memset(out, 0, size);
            }
            return false;
        }
        if (size == 0) {
            return true; // `out` may be null, as of an empty vector, and memcpy does not take that
        }
        std::memcpy(out, bytes_.data() + pos_, size);
        pos_ += size;
        return true;
    }

    template <class T>
        requires std::is_arithmetic_v<T> || std::is_enum_v<T>
    T pod() {
        T value{};
        raw(&value, sizeof(value));
        return value;
    }

    std::string string() {
        const auto size = pod<uint32_t>();
        if (failed_ || size > bytes_.size() - pos_) {
            failed_ = true;
            return {};
        }
        std::string text(reinterpret_cast<const char*>(bytes_.data() + pos_), size);
        pos_ += size;
        return text;
    }

    void skip(size_t size) {
        failed_ = failed_ || size > bytes_.size() - pos_;
        pos_ += failed_ ? 0 : size;
    }

    // For checks the reader cannot make, such as a count larger than what is left.
    void fail() { failed_ = true; }

    bool failed() const { return failed_; }

    size_t position() const { return pos_; }

    size_t remaining() const { return bytes_.size() - pos_; }

private:
    std::span<const std::byte> bytes_;
    size_t pos_ = 0;
    bool failed_ = false;
};

// Extension point, next to Codec's JSON functions:
//   static void save(BinaryWriter&, const T&);
//   static void load(BinaryReader&, T&);
//   static std::string layout();

template <class T>
void save(BinaryWriter& out, const T& value) {
    if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) {
        out.pod(value);
    } else if constexpr (std::same_as<T, std::string>) {
        out.string(value);
    } else if constexpr (detail::VecTraits<T>::value) {
        for (int i = 0; i < detail::VecTraits<T>::kSize; ++i) {
            data::save(out, value[i]);
        }
    } else if constexpr (std::same_as<T, Quat>) {
        for (const float component : to_xyzw(value)) {
            out.pod(component);
        }
    } else if constexpr (detail::VectorTraits<T>::value) {
        out.pod(static_cast<uint32_t>(value.size()));
        for (const auto& item : value) {
            data::save(out, item);
        }
    } else if constexpr (reflect::Reflected<T>) {
        reflect::for_each_field<T>([&](const auto& field) { data::save(out, value.*field.member); });
    } else {
        Codec<T>::save(out, value);
    }
}

template <class T>
void load(BinaryReader& in, T& value) {
    if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) {
        value = in.pod<T>();
    } else if constexpr (std::same_as<T, std::string>) {
        value = in.string();
    } else if constexpr (detail::VecTraits<T>::value) {
        for (int i = 0; i < detail::VecTraits<T>::kSize; ++i) {
            data::load(in, value[i]);
        }
    } else if constexpr (std::same_as<T, Quat>) {
        float xyzw[4];
        for (float& component : xyzw) {
            component = in.pod<float>();
        }
        value = quat_from_xyzw(xyzw[0], xyzw[1], xyzw[2], xyzw[3]);
    } else if constexpr (detail::VectorTraits<T>::value) {
        const auto size = in.pod<uint32_t>();
        if (size > in.remaining()) { // each item takes at least a byte: a larger count is corruption
            in.fail();
            return;
        }
        value.resize(size);
        for (auto& item : value) {
            data::load(in, item);
        }
    } else if constexpr (reflect::Reflected<T>) {
        reflect::for_each_field<T>([&](const auto& field) { data::load(in, value.*field.member); });
    } else {
        Codec<T>::load(in, value);
    }
}

// Text that changes whenever the binary format of T changes: "Transform{position:v3f4,rotation:q,...}".
template <class T>
std::string layout() {
    if constexpr (std::same_as<T, bool>) {
        return "b";
    } else if constexpr (std::is_enum_v<T>) {
        return "e" + data::layout<std::underlying_type_t<T>>();
    } else if constexpr (std::is_arithmetic_v<T>) {
        return (std::floating_point<T> ? "f" : std::is_signed_v<T> ? "i" : "u") + std::to_string(sizeof(T));
    } else if constexpr (std::same_as<T, std::string>) {
        return "s";
    } else if constexpr (detail::VecTraits<T>::value) {
        return "v" + std::to_string(detail::VecTraits<T>::kSize) + data::layout<typename T::value_type>();
    } else if constexpr (std::same_as<T, Quat>) {
        return "q";
    } else if constexpr (detail::VectorTraits<T>::value) {
        return "[" + data::layout<typename detail::VectorTraits<T>::Item>() + "]";
    } else if constexpr (reflect::Reflected<T>) {
        std::string text = std::string(reflect::info<T>().name) + "{";
        bool first = true;
        reflect::for_each_field<T>([&](const auto& field) {
            text += first ? "" : ",";
            first = false;
            text +=
                std::string(field.name) + ":" + data::layout<typename std::decay_t<decltype(field)>::Type>();
        });
        return text + "}";
    } else {
        return Codec<T>::layout();
    }
}

} // namespace nr::data
