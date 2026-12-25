#include "data/binary.h"

namespace nr::data {

void BinaryWriter::raw(const void* data, size_t size) {
    const auto* first = static_cast<const std::byte*>(data);
    bytes.insert(bytes.end(), first, first + size);
}

} // namespace nr::data
