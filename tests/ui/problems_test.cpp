#include "ui/rml_problems.h"

#include <doctest/doctest.h>

#include <ostream>
#include <string>

using nr::ui::located;

TEST_CASE("ui: every way RmlUi gives a position becomes file:line: message") {
    CHECK(located("Closing tag 'p' mismatched on ui/a.rml:7 was expecting 'div'.", "ui/a.rml", "") ==
          "ui/a.rml:7: Closing tag 'p' mismatched was expecting 'div'");
    CHECK(located("XML parse error on line 12 of ui/a.rml.", "ui/a.rml", "") ==
          "ui/a.rml:12: XML parse error");
    CHECK(located("Invalid property declaration 'colour':'red' at ui/base.rcss:3", "ui/a.rml", "") ==
          "ui/base.rcss:3: Invalid property declaration 'colour':'red'");
    CHECK(located("Syntax error parsing property declaration 'color: rde;' in ui/a.rml: 9.", "ui/a.rml",
                  "") == "ui/a.rml:9: Syntax error parsing property declaration 'color: rde;'");
}

TEST_CASE("ui: without a position, the line is the only one with what the message quotes") {
    const std::string source = "<body>\n<p>{{ score }}</p>\n<p>{{ time }} {{ times }}</p>\n{{ score }}";
    CHECK(located("Could not find variable name 'time' in data model.", "ui/a.rml", source) ==
          "ui/a.rml:3: Could not find variable name 'time' in data model");
    // In two lines: it could be either.
    CHECK(located("Could not find variable name 'score' in data model.", "ui/a.rml", source) ==
          "ui/a.rml: Could not find variable name 'score' in data model");
    CHECK(located("Something else", "ui/a.rml", source) == "ui/a.rml: Something else");
    CHECK(located("An open 'quote", "ui/a.rml", source) == "ui/a.rml: An open 'quote");
}
