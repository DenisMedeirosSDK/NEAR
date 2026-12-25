#include "ui/rml_data.h"

#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/Variant.h>

#include <cstdint>

namespace nr::ui {

namespace {

// RmlUi asks through a pointer without const, and writes only from the fields of a form, which are refused.
const json::Value& value_at(void* pointer) {
    return *static_cast<const json::Value*>(pointer);
}

class Scalar final : public Rml::VariableDefinition {
public:
    Scalar()
        : VariableDefinition(Rml::DataVariableType::Scalar) {}

    bool Get(void* pointer, Rml::Variant& out) override {
        const json::Value& value = value_at(pointer);
        switch (value.type) {
        case json::Type::Bool:
            out = value.boolean;
            return true;
        case json::Type::Number:
            if (value.integer) {
                out = value.whole;
            } else {
                out = value.number;
            }
            return true;
        case json::Type::String:
            out = value.text;
            return true;
        case json::Type::Null:
            out = Rml::String();
            return true;
        default:
            return false;
        }
    }

    bool Set(void* /*pointer*/, const Rml::Variant& /*value*/) override {
        Rml::Log::Message(Rml::Log::LT_WARNING, "Documents only read their data");
        return false;
    }
};

class Array final : public Rml::VariableDefinition {
public:
    Array()
        : VariableDefinition(Rml::DataVariableType::Array) {}

    int Size(void* pointer) override { return static_cast<int>(value_at(pointer).items.size()); }

    Rml::DataVariable Child(void* pointer, const Rml::DataAddressEntry& address) override {
        const std::vector<json::Value>& items = value_at(pointer).items;
        if (address.index >= 0 && static_cast<size_t>(address.index) < items.size()) {
            return variable_of(items[static_cast<size_t>(address.index)]);
        }
        if (address.name == "size") {
            return Rml::MakeLiteralIntVariable(static_cast<int>(items.size()));
        }
        Rml::Log::Message(Rml::Log::LT_WARNING, "There is no item %d in a list of %d", address.index,
                          static_cast<int>(items.size()));
        return {};
    }
};

class Object final : public Rml::VariableDefinition {
public:
    Object()
        : VariableDefinition(Rml::DataVariableType::Struct) {}

    Rml::DataVariable Child(void* pointer, const Rml::DataAddressEntry& address) override {
        if (const json::Value* member = value_at(pointer).find(address.name)) {
            return variable_of(*member);
        }
        Rml::Log::Message(Rml::Log::LT_WARNING, "Could not find '%s' in the data", address.name.c_str());
        return {};
    }

    Rml::StringList ReflectMemberNames() override { return {}; }
};

} // namespace

Rml::DataVariable variable_of(const json::Value& value) {
    // Without state of their own.
    static Scalar scalar;
    static Array array;
    static Object object;
    Rml::VariableDefinition* definition = &scalar;
    if (value.is(json::Type::Array)) {
        definition = &array;
    } else if (value.is(json::Type::Object)) {
        definition = &object;
    }
    return {definition, const_cast<json::Value*>(&value)};
}

} // namespace nr::ui
