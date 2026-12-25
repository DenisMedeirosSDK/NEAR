#pragma once

// How a component travels to other machines: smaller than in a snapshot, and only as exact as someone who
// looks at it needs. The default is the same bytes of a snapshot; a component that changes all the time may
// have its own.

#include "data/binary.h"
#include "sim/components.h"

namespace nr {

template <class T>
struct Wire {
    static void write(data::BinaryWriter& out, const T& value) { data::save(out, value); }

    static void read(data::BinaryReader& in, T& value) { data::load(in, value); }
};

// 15 bytes instead of 40: millimeters, up to 8 km from the origin, and a rotation right to about 0.01
// degrees. The scale comes only when there is one.
template <>
struct Wire<Transform> {
    static void write(data::BinaryWriter& out, const Transform& value);
    static void read(data::BinaryReader& in, Transform& value);
};

} // namespace nr
