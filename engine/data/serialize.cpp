#include "data/serialize.h"

namespace nr::data {

std::unexpected<Error> error_at(const ReadContext& context, json::Position at, std::string message) {
    if (at.line == 0) {
        return std::unexpected(Error{std::format("{}: {}", context.source, message), {}});
    }
    return std::unexpected(
        Error{std::format("{}:{}:{}: {}", context.source, at.line, at.column, message), {}});
}

std::unexpected<Error> expected(const ReadContext& context, const json::Value& got, std::string_view what) {
    return error_at(context, got.at, std::format("expected {}, got {}", what, json::describe(got.type)));
}

namespace detail {

std::string accepted_fields(std::string_view type, const std::vector<std::string_view>& names) {
    std::string text = std::format("{}; accepted:", type);
    for (size_t i = 0; i < names.size(); ++i) {
        text += i == 0 ? " " : ", ";
        text += names[i];
    }
    return text;
}

} // namespace detail

} // namespace nr::data
