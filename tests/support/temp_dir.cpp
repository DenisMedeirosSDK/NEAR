#include "support/temp_dir.h"

#include <atomic>
#include <format>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

int process_id() {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

} // namespace

TempDir::TempDir() {
    static std::atomic<int> counter = 0;
    path_ = std::filesystem::temp_directory_path() / std::format("near_test_{}_{}", process_id(), counter++);
    std::filesystem::remove_all(path_);
    std::filesystem::create_directories(path_);
}

TempDir::~TempDir() {
    std::error_code ignored; // a destructor must not throw; the system cleans its temp folder anyway
    std::filesystem::remove_all(path_, ignored);
}
