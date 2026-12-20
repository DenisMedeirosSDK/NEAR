#include "core/log.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

std::vector<std::string> read_lines(const std::filesystem::path& path) {
    std::ifstream stream(path);
    std::vector<std::string> lines;
    for (std::string line; std::getline(stream, line);) {
        lines.push_back(line);
    }
    return lines;
}

} // namespace

TEST_CASE("log: jsonl has one escaped object per message") {
    const TempDir temp;
    const auto path = temp / "log.jsonl";
    nr::log::init({.console_level = nr::log::Level::Error, .jsonl_path = path});
    nr::log::debug("test", "quote \" slash \\ newline \n tab \t bell \a");
    nr::log::info("test", "second {}", 2);
    nr::log::shutdown();

    const auto lines = read_lines(path);
    REQUIRE(lines.size() == 2);
    CHECK(lines[0].ends_with(
        R"("level":"debug","module":"test","msg":"quote \" slash \\ newline \n tab \t bell \u0007"})"));
    CHECK(lines[1].ends_with(R"("level":"info","module":"test","msg":"second 2"})"));
}

TEST_CASE("log: nothing is lost with several threads writing more than the queue holds") {
    const TempDir temp;
    const auto path = temp / "log.jsonl";
    nr::log::init({.console_level = nr::log::Level::Error, .jsonl_path = path});
    {
        std::vector<std::jthread> threads;
        threads.reserve(4);
        for (int t = 0; t < 4; ++t) {
            threads.emplace_back([t] {
                for (int i = 0; i < 5000; ++i) {
                    nr::log::info("test", "{} {}", t, i);
                }
            });
        }
    }
    nr::log::shutdown();
    CHECK(read_lines(path).size() == 20000);
}
