#include "sim/components.h"

#include <format>

namespace nr::data {

json::Value Codec<Entity>::write(Entity entity, const WriteContext& context) {
    if (entity == kNoEntity) {
        return json::Value::null();
    }
    const auto handle = entt::to_integral(entity);
    if (context.names != nullptr) {
        if (const std::string_view name = context.names->name_of_handle(handle); !name.empty()) {
            return json::Value::from_string(std::string(name));
        }
    }
    // A handle without a name: only from code that writes without a World. Readable, and refused on load.
    return json::Value::from_string(std::format("#{}", handle));
}

Result<void> Codec<Entity>::read(const json::Value& json, Entity& out, const ReadContext& context) {
    if (json.is(json::Type::Null)) {
        out = kNoEntity;
        return {};
    }
    if (!json.is(json::Type::String)) {
        return expected(context, json, "an entity name or null");
    }
    if (context.names == nullptr) {
        return error_at(context, json.at,
                        std::format("entity reference '{}' needs a World to resolve", json.text));
    }
    const std::optional<uint32_t> handle = context.names->find_handle(json.text);
    if (!handle) {
        return error_at(context, json.at, std::format("no entity named '{}'", json.text));
    }
    out = Entity{*handle};
    return {};
}

} // namespace nr::data
