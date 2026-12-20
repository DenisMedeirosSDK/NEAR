#include "sim/events.h"

#include "core/assert.h"

#include <algorithm>

namespace nr {

void EventTable::add(EventType type) {
    NR_ASSERT(std::ranges::find(types_, type.name, &EventType::name) == types_.end(),
              "event '{}' added to the table twice", type.name);
    types_.push_back(std::move(type));
}

} // namespace nr
