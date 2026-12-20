#include "core/error.h"

namespace nr {

std::string Error::to_string() const {
    std::string text = message;
    for (const std::string& line : context) {
        text += "\n  ";
        text += line;
    }
    return text;
}

} // namespace nr
