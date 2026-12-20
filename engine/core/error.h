#pragma once

#include <expected>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace nr {

// Expected failure: missing file, invalid data, lost connection. The message says what was received and what
// would be accepted; each caller that knows more adds a line of context.
struct Error {
    std::string message;
    std::vector<std::string> context; // innermost first

    Error&& with(std::string line) && {
        context.push_back(std::move(line));
        return std::move(*this);
    }

    std::string to_string() const;
};

template <class T>
using Result = std::expected<T, Error>;

// return nr::fail("shape '{}' is unknown, use box, sphere or capsule", name);
template <class... Args>
std::unexpected<Error> fail(std::format_string<Args...> format, Args&&... args) {
    return std::unexpected(Error{std::format(format, std::forward<Args>(args)...), {}});
}

// if (!mesh) return nr::forward_error(std::move(mesh), "while loading entity '{}'", id);
template <class T, class... Args>
std::unexpected<Error> forward_error(Result<T>&& result, std::format_string<Args...> format, Args&&... args) {
    return std::unexpected(
        std::move(result).error().with(std::format(format, std::forward<Args>(args)...)));
}

} // namespace nr
