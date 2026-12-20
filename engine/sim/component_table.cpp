#include "sim/component_table.h"

#include "core/assert.h"

namespace nr {

void ComponentTable::add(ComponentType type) {
    NR_ASSERT(find(type.name) == nullptr, "component '{}' added to the table twice", type.name);
    types_.push_back(std::move(type));
}

const ComponentType* ComponentTable::find(std::string_view name) const {
    for (const ComponentType& type : types_) {
        if (type.name == name) {
            return &type;
        }
    }
    return nullptr;
}

std::string ComponentTable::names() const {
    std::string text;
    for (const ComponentType& type : types_) {
        text += text.empty() ? type.name : ", " + type.name;
    }
    return text;
}

} // namespace nr
