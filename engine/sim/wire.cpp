#include "sim/wire.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace nr {

namespace {

constexpr double kUnitsPerMeter = 1000.0;
constexpr double kMostUnits = 8'388'607.0;           // 24 bits with sign
constexpr double kMostOfThree = 0.70710678118654752; // none but the largest of a quaternion is above it
constexpr int kBitsOfThree = 15;
constexpr double kStepsOfThree = 16'383.0; // to each side of zero
constexpr uint64_t kScaled = uint64_t{1} << 47;

void write_bytes(data::BinaryWriter& out, uint64_t bits, int count) {
    for (int i = 0; i < count; ++i) {
        out.pod(static_cast<uint8_t>(bits >> (8 * i)));
    }
}

uint64_t read_bytes(data::BinaryReader& in, int count) {
    uint64_t bits = 0;
    for (int i = 0; i < count; ++i) {
        bits |= uint64_t{in.pod<uint8_t>()} << (8 * i);
    }
    return bits;
}

} // namespace

void Wire<Transform>::write(data::BinaryWriter& out, const Transform& value) {
    for (int axis = 0; axis < 3; ++axis) {
        // What is not a number goes to the origin instead of anywhere.
        const double units = std::round(static_cast<double>(value.position[axis]) * kUnitsPerMeter);
        const double kept = std::isnan(units) ? 0.0 : std::clamp(units, -kMostUnits, kMostUnits);
        write_bytes(out, static_cast<uint64_t>(static_cast<int64_t>(kept)), 3);
    }
    // The largest of the four is left out: the others and the length of 1 give it back. Its sign is made
    // positive, because a quaternion and its opposite are the same rotation.
    const std::array<float, 4> xyzw = to_xyzw(value.rotation);
    size_t largest = 0;
    for (size_t i = 1; i < xyzw.size(); ++i) {
        largest = std::abs(xyzw[i]) > std::abs(xyzw[largest]) ? i : largest;
    }
    const double sign = xyzw[largest] < 0.f ? -1.0 : 1.0;
    uint64_t bits = largest << (3 * kBitsOfThree);
    int shift = 0;
    for (size_t i = 0; i < xyzw.size(); ++i) {
        if (i == largest) {
            continue;
        }
        const double part = std::clamp(sign * static_cast<double>(xyzw[i]) / kMostOfThree, -1.0, 1.0);
        const auto steps = static_cast<int64_t>(std::round(part * kStepsOfThree) + kStepsOfThree);
        bits |= static_cast<uint64_t>(steps) << shift;
        shift += kBitsOfThree;
    }
    const bool scaled = value.scale != Vec3(1.f);
    write_bytes(out, bits | (scaled ? kScaled : 0), 6);
    if (scaled) {
        data::save(out, value.scale);
    }
}

void Wire<Transform>::read(data::BinaryReader& in, Transform& value) {
    for (int axis = 0; axis < 3; ++axis) {
        auto units = static_cast<int32_t>(read_bytes(in, 3));
        units = units >= 0x800000 ? units - 0x1000000 : units;
        value.position[axis] = static_cast<float>(static_cast<double>(units) / kUnitsPerMeter);
    }
    const uint64_t bits = read_bytes(in, 6);
    const size_t largest = (bits >> (3 * kBitsOfThree)) & 3u;
    std::array<double, 4> xyzw{};
    double left = 1.0;
    int shift = 0;
    for (size_t i = 0; i < xyzw.size(); ++i) {
        if (i == largest) {
            continue;
        }
        const uint64_t steps = (bits >> shift) & ((1u << kBitsOfThree) - 1u);
        xyzw[i] = (static_cast<double>(steps) - kStepsOfThree) / kStepsOfThree * kMostOfThree;
        left -= xyzw[i] * xyzw[i];
        shift += kBitsOfThree;
    }
    xyzw[largest] = std::sqrt(std::max(left, 0.0));
    value.rotation = quat_from_xyzw(static_cast<float>(xyzw[0]), static_cast<float>(xyzw[1]),
                                    static_cast<float>(xyzw[2]), static_cast<float>(xyzw[3]));
    value.scale = Vec3(1.f);
    if ((bits & kScaled) != 0) {
        data::load(in, value.scale);
    }
}

} // namespace nr
