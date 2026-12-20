// Proves that every supported compiler accepts the C++23 features the project allows.
#include <doctest/doctest.h>

#include <expected>
#include <format>
#include <print>
#include <string>

namespace {

struct Counter {
    int value = 0;

    auto&& add(this auto&& self, int amount) {
        self.value += amount;
        return self;
    }
};

std::expected<int, std::string> parse_positive(int value) {
    if (value < 0) {
        return std::unexpected(std::format("{} is negative", value));
    }
    return value;
}

} // namespace

TEST_CASE("toolchain: C++23 subset works") {
    CHECK(parse_positive(3).value() == 3);
    CHECK(parse_positive(-1).error() == "-1 is negative");

    Counter counter;
    counter.add(2).add(3);
    CHECK(counter.value == 5);

    std::println("toolchain: __cplusplus = {}", __cplusplus);
}
