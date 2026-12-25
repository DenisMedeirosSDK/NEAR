#include "ui/rml_problems.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>

namespace nr::ui {

namespace {

bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

bool is_word(char c) {
    return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
}

size_t digits_from(std::string_view text, size_t start) {
    size_t end = start;
    while (end < text.size() && is_digit(text[end])) {
        ++end;
    }
    return end - start;
}

// The word before `end`, where a path was found, so that "at ui/a.rml:3" leaves no "at" behind.
size_t without_preposition(std::string_view text, size_t end) {
    for (const std::string_view word : {" at ", " on ", " in ", " At "}) {
        if (text.substr(0, end).ends_with(word)) {
            return end - word.size();
        }
    }
    return end;
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.back() == ' ' || text.back() == '.' || text.back() == '\n')) {
        text.remove_suffix(1);
    }
    while (!text.empty() && (text.front() == ' ' || text.front() == '.')) {
        text.remove_prefix(1);
    }
    return text;
}

std::string compose(std::string_view path, std::string_view line, std::string_view before,
                    std::string_view after) {
    before = trimmed(before);
    after = trimmed(after);
    return std::format("{}:{}: {}{}{}", path, line, before, before.empty() || after.empty() ? "" : " ",
                       after);
}

// "... at ui/a.rcss:3 ..." and "... in ui/a.rcss: 3."
std::optional<std::string> path_then_line(std::string_view message) {
    for (const std::string_view extension : {".rml:", ".rcss:"}) {
        const size_t found = message.find(extension);
        if (found == std::string_view::npos) {
            continue;
        }
        const size_t colon = found + extension.size() - 1;
        const size_t number = message.find_first_not_of(' ', colon + 1);
        if (number == std::string_view::npos || digits_from(message, number) == 0) {
            continue;
        }
        const size_t space = message.rfind(' ', found);
        const size_t start = space == std::string_view::npos ? 0 : space + 1;
        const size_t end = number + digits_from(message, number);
        return compose(message.substr(start, colon - start), message.substr(number, end - number),
                       message.substr(0, without_preposition(message, start)), message.substr(end));
    }
    return std::nullopt;
}

// "XML parse error on line 3 of ui/a.rml."
std::optional<std::string> line_then_path(std::string_view message) {
    constexpr std::string_view kOnLine = " on line ";
    constexpr std::string_view kOf = " of ";
    const size_t found = message.find(kOnLine);
    if (found == std::string_view::npos) {
        return std::nullopt;
    }
    const size_t number = found + kOnLine.size();
    const size_t count = digits_from(message, number);
    if (count == 0 || !message.substr(number + count).starts_with(kOf)) {
        return std::nullopt;
    }
    return compose(trimmed(message.substr(number + count + kOf.size())), message.substr(number, count),
                   message.substr(0, found), {});
}

// The only line with `word` whole, or 0.
uint32_t only_line_with(std::string_view source, std::string_view word) {
    uint32_t found = 0;
    uint32_t line = 1;
    for (size_t start = 0; start <= source.size() && !word.empty(); ++line) {
        const size_t end = std::min(source.find('\n', start), source.size());
        const std::string_view text = source.substr(start, end - start);
        for (size_t at = text.find(word); at != std::string_view::npos; at = text.find(word, at + 1)) {
            const size_t after = at + word.size();
            if ((at == 0 || !is_word(text[at - 1])) && (after == text.size() || !is_word(text[after]))) {
                if (found != 0) {
                    return 0;
                }
                found = line;
                break;
            }
        }
        start = end + 1;
    }
    return found;
}

} // namespace

std::string located(std::string_view message, std::string_view document, std::string_view source) {
    if (std::optional<std::string> text = path_then_line(message)) {
        return *std::move(text);
    }
    if (std::optional<std::string> text = line_then_path(message)) {
        return *std::move(text);
    }
    for (size_t open = message.find('\''); open != std::string_view::npos;) {
        const size_t close = message.find('\'', open + 1);
        if (close == std::string_view::npos) {
            break;
        }
        if (const uint32_t line = only_line_with(source, message.substr(open + 1, close - open - 1))) {
            return std::format("{}:{}: {}", document, line, trimmed(message));
        }
        open = message.find('\'', close + 1);
    }
    return std::format("{}: {}", document, trimmed(message));
}

} // namespace nr::ui
