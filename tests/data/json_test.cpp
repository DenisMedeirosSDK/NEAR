#include "data/json.h"

#include <doctest/doctest.h>

#include <string>

using nr::json::Style;
using nr::json::Type;
using nr::json::Value;

namespace {

std::string error_of(std::string_view text) {
    auto result = nr::json::parse(text, "test.json");
    REQUIRE_FALSE(result);
    return result.error().to_string();
}

} // namespace

TEST_CASE("json: canonical text survives a round trip byte for byte") {
    const std::string text = R"({
  "version": 1,
  "name": "crate \"01\"\nline two",
  "position": [0, 4.5, -0.25],
  "empty": {},
  "list": [],
  "nested": [
    {
      "a": true,
      "b": null
    }
  ],
  "big": 1e+300,
  "accent": "ação"
}
)";
    auto parsed = nr::json::parse(text, "test.json");
    REQUIRE(parsed);
    CHECK(nr::json::write(*parsed) == text);
}

TEST_CASE("json: numbers are written in their shortest exact form") {
    CHECK(nr::json::write(Value::from_float(0.1f), Style::Compact) == "0.1");
    CHECK(nr::json::write(Value::from_double(0.1), Style::Compact) == "0.1");
    CHECK(nr::json::write(Value::from_float(4.f), Style::Compact) == "4");
    CHECK(nr::json::write(Value::from_int(-12), Style::Compact) == "-12");
    // A float written as a double would print 0.10000000149011612.
    CHECK(nr::json::write(Value::from_double(0.1f), Style::Compact) == "0.10000000149011612");
}

TEST_CASE("json: integers keep every digit") {
    auto parsed = nr::json::parse("[9007199254740993, 1.0, 1e2]", "test.json");
    REQUIRE(parsed);
    CHECK(parsed->items[0].integer);
    CHECK(parsed->items[0].whole == 9007199254740993);
    CHECK_FALSE(parsed->items[1].integer);
    CHECK_FALSE(parsed->items[2].integer);
}

TEST_CASE("json: compact style is one line") {
    Value object = Value::object();
    object.add("tick", Value::from_int(3));
    Value list = Value::array();
    list.push(Value::from_bool(true));
    list.push(Value::from_string("x"));
    object.add("list", std::move(list));
    CHECK(nr::json::write(object, Style::Compact) == R"({"tick":3,"list":[true,"x"]})");
}

TEST_CASE("json: errors say file, line, column and what was expected") {
    CHECK(error_of("{\n  \"a\": 1\n  \"b\": 2\n}") ==
          "test.json:3:3: expected ',' or '}' after a member, got '\"'");
    CHECK(error_of("[1, 2,]") == "test.json:1:7: trailing comma before ']' is not allowed in JSON");
    CHECK(error_of("{\"a\": 1, \"a\": 2}") ==
          "test.json:1:10: key \"a\" repeated; the first one is on line 1");
    CHECK(error_of("{\"a\": tru}") ==
          "test.json:1:7: expected a value (true, false, null, a number, a string, [ or {)");
    CHECK(error_of("[01]") == "test.json:1:3: numbers cannot have leading zeros");
    CHECK(error_of("\"abc") == "test.json:1:1: string not closed: missing '\"'");
    CHECK(error_of("{} x") == "test.json:1:4: unexpected text after the end of the document");
    CHECK(error_of("") == "test.json:1:1: unexpected end of the document, expected a value");
}

TEST_CASE("json: escapes and surrogate pairs decode to UTF-8") {
    auto parsed = nr::json::parse(R"(["\u00e7\u00e3o", "\ud83d\ude00", "tab\there"])", "test.json");
    REQUIRE(parsed);
    CHECK(parsed->items[0].text == "ção");
    CHECK(parsed->items[1].text == "\xF0\x9F\x98\x80");
    CHECK(parsed->items[2].text == "tab\there");
    CHECK(nr::json::write(parsed->items[2], Style::Compact) == R"("tab\there")");
}

TEST_CASE("json: values remember where they came from") {
    auto parsed = nr::json::parse("{\n  \"a\": [1,\n    true]\n}", "test.json");
    REQUIRE(parsed);
    const Value* a = parsed->find("a");
    REQUIRE(a != nullptr);
    CHECK(a->at.line == 2);
    CHECK(a->at.column == 8);
    CHECK(a->items[1].at.line == 3);
    CHECK(a->items[1].is(Type::Bool));
    CHECK(parsed->members[0].at.column == 3);
}
