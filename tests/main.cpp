#define DOCTEST_CONFIG_IMPLEMENT
// A crash goes to nr::handle_crashes, which writes where it was; doctest would only say that there was one.
#define DOCTEST_CONFIG_NO_WINDOWS_SEH
#define DOCTEST_CONFIG_NO_POSIX_SIGNALS
#include "core/assert.h"
#include "support/death.h"

#include <doctest/doctest.h>

#include <cstdio>
#include <string>

namespace {

const doctest::TestCaseData* g_running = nullptr;

// Remembers which test is running, for when it crashes.
struct Running final : doctest::IReporter {
    explicit Running(const doctest::ContextOptions& /*options*/) {}

    void report_query(const doctest::QueryData& /*query*/) override {}

    void test_run_start() override {}

    void test_run_end(const doctest::TestRunStats& /*stats*/) override {}

    void test_case_start(const doctest::TestCaseData& test) override { g_running = &test; }

    void test_case_reenter(const doctest::TestCaseData& /*test*/) override {}

    void test_case_end(const doctest::CurrentTestCaseStats& /*stats*/) override { g_running = nullptr; }

    void test_case_exception(const doctest::TestCaseException& /*exception*/) override {}

    void subcase_start(const doctest::SubcaseSignature& /*subcase*/) override {}

    void subcase_end() override {}

    void log_assert(const doctest::AssertData& /*assertion*/) override {}

    void log_message(const doctest::MessageData& /*message*/) override {}

    void test_case_skipped(const doctest::TestCaseData& /*test*/) override {}
};

} // namespace

DOCTEST_REGISTER_LISTENER("running", 1, Running);

int main(int argc, char** argv) {
    nr::handle_crashes();
    if (death::handle_child(argc, argv)) {
        return 0;
    }
    nr::on_crash([](const std::string& /*what*/) {
        if (g_running != nullptr) {
            std::fprintf(stderr, "%s(%u): the test that crashed: %s\n", g_running->m_file.c_str(),
                         g_running->m_line, g_running->m_name);
        }
    });
    return doctest::Context(argc, argv).run();
}
