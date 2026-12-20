#include "core/assert.h"
#include "core/error.h"
#include "support/death.h"

#include <doctest/doctest.h>

namespace {

nr::Result<int> load_shape(std::string_view name) {
    if (name != "box") {
        return nr::fail("shape '{}' is unknown, use box", name);
    }
    return 1;
}

nr::Result<int> load_entity(std::string_view shape) {
    auto result = load_shape(shape);
    if (!result) {
        return nr::forward_error(std::move(result), "while loading entity '{}'", "crate_01");
    }
    return result;
}

} // namespace

TEST_CASE("error: carries the context of each caller") {
    CHECK(load_entity("box").value() == 1);
    const auto result = load_entity("cube");
    REQUIRE_FALSE(result);
    CHECK(result.error().to_string() ==
          "shape 'cube' is unknown, use box\n  while loading entity 'crate_01'");
}

TEST_CASE("assert: passes silently when the condition holds") {
    NR_ASSERT(1 + 1 == 2, "arithmetic works");
}

#if NR_ASSERTS
TEST_CASE("assert: failure ends the process with a code and explains itself") {
    const auto outcome = death::run("assert_with_queued_log");
    CHECK(outcome.exit_code == nr::kAssertExitCode);
    CHECK(outcome.output.contains("NR_ASSERT(lives >= 0) failed: lives is -1"));
    CHECK(outcome.output.contains("death.cpp:"));
    // Messages still in the queue must come out, and before the assert.
    const auto last_message = outcome.output.find("queued 99");
    REQUIRE(last_message != std::string::npos);
    CHECK(last_message < outcome.output.find("NR_ASSERT"));
}
#endif
