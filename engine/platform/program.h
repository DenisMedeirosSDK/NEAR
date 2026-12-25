#pragma once

// Another program, running beside this one. What it writes goes where this one's does.

#include "core/error.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nr::platform {

class Program {
public:
    static Result<Program> start(const std::filesystem::path& file,
                                 const std::vector<std::string>& arguments);

    Program(Program&&) noexcept;
    Program& operator=(Program&&) noexcept;
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;
    // Stops it, if it is still running.
    ~Program();

    // The exit code, once it has ended: not 0 when it failed or crashed.
    std::optional<int> ended() const;

private:
    struct Impl;
    explicit Program(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace nr::platform
