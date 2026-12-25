#pragma once

// Internal to engine/ui: a JSON value as a variable of a document.

#include "data/json.h"

#include <RmlUi/Core/DataVariable.h>

namespace nr::ui {

// Reads `value` in place: it must outlive the document, and keep its type.
Rml::DataVariable variable_of(const json::Value& value);

} // namespace nr::ui
