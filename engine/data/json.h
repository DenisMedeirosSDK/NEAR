#pragma once

// JSON with positions and a canonical writer. Every text file of the project goes through here, so the same
// data always produces the same bytes and an error always says where it is (docs/ARQUITETURA.md, section 5).

#include "core/error.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace nr::json {

enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

// Line and column start at 1. Zero means the value was made in code, not read from a file.
struct Position {
    uint32_t line = 0;
    uint32_t column = 0;
};

struct Member;

struct Value {
    Type type = Type::Null;
    bool boolean = false;
    // Numbers: `integer` when the text had no fraction or exponent and fits in int64 (then `whole` is exact).
    // `single` marks a value made from a float, written with the float's shortest form ("0.1", not
    // "0.10000000149011612").
    bool integer = false;
    bool single = false;
    int64_t whole = 0;
    double number = 0;
    std::string text;
    std::vector<Value> items;
    std::vector<Member> members; // in file order; keys are unique
    Position at;

    static Value null();
    static Value from_bool(bool value);
    static Value from_int(int64_t value);
    static Value from_double(double value);
    static Value from_float(float value);
    static Value from_string(std::string value);
    static Value array();
    static Value object();

    bool is(Type t) const { return type == t; }

    const Value* find(std::string_view key) const;
    Value* find(std::string_view key);
    // Appends; the key must not exist yet.
    Value& add(std::string key, Value value);
    void push(Value value);
};

struct Member {
    std::string key;
    Value value;
    Position at; // of the key
};

// Same content, ignoring positions and how numbers were made.
bool same(const Value& a, const Value& b);

// "a number", "an object": for messages such as "expected a string, got a number".
std::string_view describe(Type type);

// Strict RFC 8259: no comments, no trailing commas, no duplicate keys. `source` names the file in errors:
// "scenes/arena.json:12:5: expected ',' or '}' after a member". `first_line` numbers the text when it is one
// line of a larger file (JSONL).
Result<Value> parse(std::string_view text, std::string_view source, uint32_t first_line = 1);

enum class Style : uint8_t {
    // Two spaces, one member per line, short arrays of scalars on one line, newline at the end. The format
    // of every file in assets/.
    Pretty,
    // One line, no spaces. For JSONL (replays, event dumps).
    Compact,
};

// Canonical: members in the order they are in the Value, numbers in their shortest exact form.
std::string write(const Value& value, Style style = Style::Pretty);

} // namespace nr::json
