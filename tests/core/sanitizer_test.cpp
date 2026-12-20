// Proves that each sanitizer build really catches its kind of bug, instead of silently doing nothing.
#include "support/death.h"

#include <doctest/doctest.h>

#if NR_SANITIZER_ADDRESS
TEST_CASE("sanitizer: address catches a heap overflow") {
    const auto outcome = death::run("heap_overflow");
    CHECK(outcome.exit_code != 0);
    CHECK(outcome.output.contains("heap-buffer-overflow"));
}
#endif

#if NR_SANITIZER_UNDEFINED
TEST_CASE("sanitizer: undefined catches a signed overflow") {
    const auto outcome = death::run("signed_overflow");
    CHECK(outcome.exit_code != 0);
    CHECK(outcome.output.contains("signed integer overflow"));
}
#endif

#if NR_SANITIZER_THREAD
TEST_CASE("sanitizer: thread catches a data race") {
    const auto outcome = death::run("data_race");
    CHECK(outcome.exit_code != 0);
    CHECK(outcome.output.contains("data race"));
}
#endif
