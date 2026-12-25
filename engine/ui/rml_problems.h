#pragma once

// Internal to engine/ui: what RmlUi has to say about a document, as errors that name the file and the line.

#include <string>
#include <string_view>

namespace nr::ui {

// RmlUi writes the position in the middle of the sentence, in a few ways, or not at all. Always gives
// "ui/menu.rml:12: what is wrong". Without a position, it is `document`, whose text is `source`; the line is
// only given when what the message quotes is in a single one.
std::string located(std::string_view message, std::string_view document, std::string_view source);

} // namespace nr::ui
