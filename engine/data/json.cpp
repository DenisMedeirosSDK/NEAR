#include "data/json.h"

#include "core/assert.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <system_error>
#include <utility>

namespace nr::json {

Value Value::null() {
    return {};
}

Value Value::from_bool(bool value) {
    Value v;
    v.type = Type::Bool;
    v.boolean = value;
    return v;
}

Value Value::from_int(int64_t value) {
    Value v;
    v.type = Type::Number;
    v.integer = true;
    v.whole = value;
    v.number = static_cast<double>(value);
    return v;
}

Value Value::from_double(double value) {
    NR_ASSERT(std::isfinite(value), "JSON has no NaN or infinity; got {}", value);
    Value v;
    v.type = Type::Number;
    v.number = value;
    return v;
}

Value Value::from_float(float value) {
    Value v = from_double(value);
    v.single = true;
    return v;
}

Value Value::from_string(std::string value) {
    Value v;
    v.type = Type::String;
    v.text = std::move(value);
    return v;
}

Value Value::array() {
    Value v;
    v.type = Type::Array;
    return v;
}

Value Value::object() {
    Value v;
    v.type = Type::Object;
    return v;
}

const Value* Value::find(std::string_view key) const {
    for (const Member& member : members) {
        if (member.key == key) {
            return &member.value;
        }
    }
    return nullptr;
}

Value* Value::find(std::string_view key) {
    return const_cast<Value*>(std::as_const(*this).find(key));
}

Value& Value::add(std::string key, Value value) {
    NR_ASSERT(type == Type::Object, "add() on a JSON {}", describe(type));
    NR_ASSERT(find(key) == nullptr, "key '{}' added twice", key);
    members.push_back({std::move(key), std::move(value), {}});
    return members.back().value;
}

void Value::push(Value value) {
    NR_ASSERT(type == Type::Array, "push() on a JSON {}", describe(type));
    items.push_back(std::move(value));
}

bool same(const Value& a, const Value& b) {
    if (a.type != b.type) {
        return false;
    }
    switch (a.type) {
    case Type::Null:
        return true;
    case Type::Bool:
        return a.boolean == b.boolean;
    case Type::Number:
        return a.integer && b.integer ? a.whole == b.whole : a.number == b.number;
    case Type::String:
        return a.text == b.text;
    case Type::Array:
        return std::ranges::equal(a.items, b.items, same);
    case Type::Object:
        return std::ranges::equal(a.members, b.members, [](const Member& x, const Member& y) {
            return x.key == y.key && same(x.value, y.value);
        });
    }
    return false;
}

std::string_view describe(Type type) {
    switch (type) {
    case Type::Null:
        return "null";
    case Type::Bool:
        return "a boolean";
    case Type::Number:
        return "a number";
    case Type::String:
        return "a string";
    case Type::Array:
        return "an array";
    case Type::Object:
        return "an object";
    }
    return "?";
}

// ---------------------------------------------------------------------------------------------------------
// Parser

namespace {

constexpr int kMaxDepth = 200;

class Parser {
public:
    Parser(std::string_view text, std::string_view source, uint32_t first_line)
        : text_(text)
        , source_(source)
        , line_(first_line) {}

    Result<Value> run() {
        if (text_.starts_with("\xEF\xBB\xBF")) {
            pos_ = 3; // UTF-8 byte order mark, written by some Windows editors
        }
        skip_space();
        Value root;
        if (Result<void> parsed = parse_value(root, 0); !parsed) {
            return std::unexpected(std::move(parsed).error());
        }
        skip_space();
        if (pos_ < text_.size()) {
            return fail_here("unexpected text after the end of the document");
        }
        return root;
    }

private:
    std::string_view text_;
    std::string_view source_;
    size_t pos_ = 0;
    uint32_t line_ = 1;
    size_t line_start_ = 0;

    Position here() const { return {line_, static_cast<uint32_t>(pos_ - line_start_ + 1)}; }

    bool at_end() const { return pos_ >= text_.size(); }

    char peek() const { return text_[pos_]; }

    std::unexpected<Error> fail_at(Position at, std::string_view message) const {
        return nr::fail("{}:{}:{}: {}", source_, at.line, at.column, message);
    }

    std::unexpected<Error> fail_here(std::string_view message) const { return fail_at(here(), message); }

    std::string shown_char() const {
        if (at_end()) {
            return "the end of the document";
        }
        const auto c = static_cast<unsigned char>(peek());
        return c >= 0x20 && c < 0x7f ? std::format("'{}'", peek()) : std::format("byte 0x{:02X}", c);
    }

    void skip_space() {
        while (!at_end()) {
            const char c = peek();
            if (c == '\n') {
                ++pos_;
                ++line_;
                line_start_ = pos_;
            } else if (c == ' ' || c == '\t' || c == '\r') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    Result<void> parse_value(Value& out, int depth) {
        if (depth > kMaxDepth) {
            return fail_here(std::format("nesting deeper than {} levels", kMaxDepth));
        }
        if (at_end()) {
            return fail_here("unexpected end of the document, expected a value");
        }
        out.at = here();
        switch (peek()) {
        case '{':
            return parse_object(out, depth);
        case '[':
            return parse_array(out, depth);
        case '"':
            out.type = Type::String;
            return parse_string(out.text);
        case 't':
            return parse_literal(out, "true", Value::from_bool(true));
        case 'f':
            return parse_literal(out, "false", Value::from_bool(false));
        case 'n':
            return parse_literal(out, "null", Value::null());
        default:
            if (peek() == '-' || (peek() >= '0' && peek() <= '9')) {
                return parse_number(out);
            }
            return fail_here(std::format("expected a value, got {}", shown_char()));
        }
    }

    Result<void> parse_literal(Value& out, std::string_view word, Value value) {
        if (text_.substr(pos_, word.size()) != word) {
            return fail_here("expected a value (true, false, null, a number, a string, [ or {)");
        }
        const Position at = out.at;
        out = std::move(value);
        out.at = at;
        pos_ += word.size();
        return {};
    }

    Result<void> parse_object(Value& out, int depth) {
        out.type = Type::Object;
        ++pos_;
        skip_space();
        if (!at_end() && peek() == '}') {
            ++pos_;
            return {};
        }
        while (true) {
            if (at_end() || peek() != '"') {
                return fail_here(std::format("expected a key in double quotes, got {}", shown_char()));
            }
            Member member;
            member.at = here();
            if (Result<void> key = parse_string(member.key); !key) {
                return key;
            }
            skip_space();
            if (at_end() || peek() != ':') {
                return fail_here(
                    std::format("expected ':' after key \"{}\", got {}", member.key, shown_char()));
            }
            ++pos_;
            skip_space();
            if (Result<void> value = parse_value(member.value, depth + 1); !value) {
                return value;
            }
            out.members.push_back(std::move(member));
            skip_space();
            if (!at_end() && peek() == ',') {
                ++pos_;
                skip_space();
                if (!at_end() && peek() == '}') {
                    return fail_here("trailing comma before '}' is not allowed in JSON");
                }
                continue;
            }
            if (!at_end() && peek() == '}') {
                ++pos_;
                break;
            }
            return fail_here(std::format("expected ',' or '}}' after a member, got {}", shown_char()));
        }
        return check_duplicates(out);
    }

    // Sorting is O(n log n): scenes have thousands of entities in one object.
    Result<void> check_duplicates(const Value& object) const {
        std::vector<const Member*> sorted;
        sorted.reserve(object.members.size());
        for (const Member& member : object.members) {
            sorted.push_back(&member);
        }
        std::ranges::stable_sort(sorted, {}, &Member::key);
        for (size_t i = 1; i < sorted.size(); ++i) {
            if (sorted[i]->key == sorted[i - 1]->key) {
                return fail_at(sorted[i]->at, std::format("key \"{}\" repeated; the first one is on line {}",
                                                          sorted[i]->key, sorted[i - 1]->at.line));
            }
        }
        return {};
    }

    Result<void> parse_array(Value& out, int depth) {
        out.type = Type::Array;
        ++pos_;
        skip_space();
        if (!at_end() && peek() == ']') {
            ++pos_;
            return {};
        }
        while (true) {
            Value item;
            if (Result<void> value = parse_value(item, depth + 1); !value) {
                return value;
            }
            out.items.push_back(std::move(item));
            skip_space();
            if (!at_end() && peek() == ',') {
                ++pos_;
                skip_space();
                if (!at_end() && peek() == ']') {
                    return fail_here("trailing comma before ']' is not allowed in JSON");
                }
                continue;
            }
            if (!at_end() && peek() == ']') {
                ++pos_;
                return {};
            }
            return fail_here(std::format("expected ',' or ']' after an item, got {}", shown_char()));
        }
    }

    static void append_utf8(std::string& out, uint32_t code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    Result<uint32_t> parse_hex4() {
        if (pos_ + 4 > text_.size()) {
            return fail_here("\\u needs four hex digits");
        }
        uint32_t code = 0;
        const char* begin = text_.data() + pos_;
        const auto [end, ec] = std::from_chars(begin, begin + 4, code, 16);
        if (ec != std::errc{} || end != begin + 4) {
            return fail_here("\\u needs four hex digits");
        }
        pos_ += 4;
        return code;
    }

    Result<void> parse_string(std::string& out) {
        const Position start = here();
        ++pos_; // opening quote
        while (true) {
            if (at_end()) {
                return fail_at(start, "string not closed: missing '\"'");
            }
            const char c = peek();
            if (c == '"') {
                ++pos_;
                return {};
            }
            if (static_cast<unsigned char>(c) < 0x20) {
                return fail_here("control character inside a string; write it as \\n, \\t or \\u00XX");
            }
            if (c != '\\') {
                out += c;
                ++pos_;
                continue;
            }
            ++pos_;
            if (at_end()) {
                return fail_at(start, "string not closed: missing '\"'");
            }
            const char escape = peek();
            ++pos_;
            switch (escape) {
            case '"':
            case '\\':
            case '/':
                out += escape;
                break;
            case 'b':
                out += '\b';
                break;
            case 'f':
                out += '\f';
                break;
            case 'n':
                out += '\n';
                break;
            case 'r':
                out += '\r';
                break;
            case 't':
                out += '\t';
                break;
            case 'u': {
                Result<uint32_t> code = parse_hex4();
                if (!code) {
                    return std::unexpected(std::move(code).error());
                }
                uint32_t value = *code;
                if (value >= 0xD800 && value <= 0xDBFF) {
                    if (text_.substr(pos_, 2) != "\\u") {
                        return fail_here("high surrogate without the low surrogate that must follow it");
                    }
                    pos_ += 2;
                    Result<uint32_t> low = parse_hex4();
                    if (!low) {
                        return std::unexpected(std::move(low).error());
                    }
                    if (*low < 0xDC00 || *low > 0xDFFF) {
                        return fail_here("expected a low surrogate (\\uDC00 to \\uDFFF)");
                    }
                    value = 0x10000 + ((value - 0xD800) << 10) + (*low - 0xDC00);
                } else if (value >= 0xDC00 && value <= 0xDFFF) {
                    return fail_here("low surrogate without a high surrogate before it");
                }
                append_utf8(out, value);
                break;
            }
            default:
                return fail_here(std::format("unknown escape '\\{}'", escape));
            }
        }
    }

    Result<void> parse_number(Value& out) {
        const size_t begin = pos_;
        auto digits = [&] {
            const size_t start = pos_;
            while (!at_end() && peek() >= '0' && peek() <= '9') {
                ++pos_;
            }
            return pos_ - start;
        };
        if (peek() == '-') {
            ++pos_;
        }
        if (!at_end() && peek() == '0') {
            ++pos_;
            if (!at_end() && peek() >= '0' && peek() <= '9') {
                return fail_here("numbers cannot have leading zeros");
            }
        } else if (digits() == 0) {
            return fail_here("expected a digit");
        }
        bool fraction = false;
        if (!at_end() && peek() == '.') {
            ++pos_;
            fraction = true;
            if (digits() == 0) {
                return fail_here("expected a digit after '.'");
            }
        }
        if (!at_end() && (peek() == 'e' || peek() == 'E')) {
            ++pos_;
            fraction = true;
            if (!at_end() && (peek() == '+' || peek() == '-')) {
                ++pos_;
            }
            if (digits() == 0) {
                return fail_here("expected a digit in the exponent");
            }
        }
        const char* first = text_.data() + begin;
        const char* last = text_.data() + pos_;
        out.type = Type::Number;
        if (!fraction) {
            const auto [end, ec] = std::from_chars(first, last, out.whole);
            out.integer = ec == std::errc{} && end == last;
        }
        const auto [end, ec] = std::from_chars(first, last, out.number);
        if (ec != std::errc{} || end != last) {
            return fail_at(out.at, "number out of the range of a double");
        }
        return {};
    }
};

// ---------------------------------------------------------------------------------------------------------
// Writer

void write_string(std::string& out, std::string_view text) {
    out += '"';
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out += std::format("\\u{:04X}", static_cast<unsigned>(c));
            } else {
                out += c;
            }
        }
    }
    out += '"';
}

void write_number(std::string& out, const Value& value) {
    char buffer[32];
    std::to_chars_result result{};
    if (value.integer) {
        result = std::to_chars(buffer, buffer + sizeof(buffer), value.whole);
    } else if (value.single) {
        result = std::to_chars(buffer, buffer + sizeof(buffer), static_cast<float>(value.number));
    } else {
        result = std::to_chars(buffer, buffer + sizeof(buffer), value.number);
    }
    NR_ASSERT(result.ec == std::errc{}, "number did not fit the buffer");
    out.append(buffer, result.ptr);
}

bool is_scalar(const Value& value) {
    return value.type != Type::Array && value.type != Type::Object;
}

constexpr size_t kMaxInlineItems = 16;

void write_value(std::string& out, const Value& value, Style style, int indent) {
    const bool pretty = style == Style::Pretty;
    auto newline = [&](int level) {
        out += '\n';
        out.append(static_cast<size_t>(level) * 2, ' ');
    };
    switch (value.type) {
    case Type::Null:
        out += "null";
        break;
    case Type::Bool:
        out += value.boolean ? "true" : "false";
        break;
    case Type::Number:
        write_number(out, value);
        break;
    case Type::String:
        write_string(out, value.text);
        break;
    case Type::Array: {
        if (value.items.empty()) {
            out += "[]";
            break;
        }
        const bool inline_items =
            !pretty || (value.items.size() <= kMaxInlineItems && std::ranges::all_of(value.items, is_scalar));
        out += '[';
        for (size_t i = 0; i < value.items.size(); ++i) {
            if (i > 0) {
                out += inline_items && pretty ? ", " : ",";
            }
            if (!inline_items) {
                newline(indent + 1);
            }
            write_value(out, value.items[i], style, indent + 1);
        }
        if (!inline_items) {
            newline(indent);
        }
        out += ']';
        break;
    }
    case Type::Object: {
        if (value.members.empty()) {
            out += "{}";
            break;
        }
        out += '{';
        for (size_t i = 0; i < value.members.size(); ++i) {
            if (i > 0) {
                out += ',';
            }
            if (pretty) {
                newline(indent + 1);
            }
            write_string(out, value.members[i].key);
            out += pretty ? ": " : ":";
            write_value(out, value.members[i].value, style, indent + 1);
        }
        if (pretty) {
            newline(indent);
        }
        out += '}';
        break;
    }
    }
}

} // namespace

Result<Value> parse(std::string_view text, std::string_view source, uint32_t first_line) {
    return Parser(text, source, first_line).run();
}

std::string write(const Value& value, Style style) {
    std::string out;
    write_value(out, value, style, 0);
    if (style == Style::Pretty) {
        out += '\n';
    }
    return out;
}

} // namespace nr::json
