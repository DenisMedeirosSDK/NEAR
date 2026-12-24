// Cooks the assets that changed. `near cook` and every command that draws run it first.

#include "cook/cook.h"
#include "core/assert.h"
#include "core/file.h"

#include <cstdio>
#include <print>
#include <string_view>

namespace {

constexpr std::string_view kUsage = R"(usage: near_cooker [options]
  --assets DIR  folder with the sources (default assets)
  --output DIR  where the cooked files go, and are removed when their source is gone (default .near/cooked)
  --force       cook everything, also what did not change)";

} // namespace

int main(int argc, char** argv) {
    nr::handle_crashes();
    std::string_view assets = "assets";
    std::string_view output = ".near/cooked";
    bool force = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--force") {
            force = true;
        } else if ((arg == "--assets" || arg == "--output") && i + 1 < argc) {
            (arg == "--assets" ? assets : output) = argv[++i];
        } else {
            std::println(stderr, "error: unknown option or missing value: '{}'\n{}", arg, kUsage);
            return 2;
        }
    }
    const nr::Result<nr::cook::Report> report =
        nr::cook::cook(nr::path_from_utf8(assets), nr::path_from_utf8(output), force);
    if (!report) {
        std::println(stderr, "error: {}", report.error().to_string());
        return 1;
    }
    for (const nr::Error& error : report->errors) {
        std::println("error: {}", error.to_string());
    }
    for (const std::string& name : report->cooked) {
        std::println("cooked {}", name);
    }
    for (const std::string& name : report->removed) {
        std::println("removed {}", name);
    }
    std::println("{} cooked, {} up to date, {} removed, {} failed", report->cooked.size(), report->current,
                 report->removed.size(), report->errors.size());
    return report->errors.empty() ? 0 : 1;
}
