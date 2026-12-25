#include "platform/program.h"

#include "core/file.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>

#include <system_error>
#include <utility>

namespace nr::platform {

struct Program::Impl {
    SDL_Process* process = nullptr;

    explicit Impl(SDL_Process* started)
        : process(started) {}

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    ~Impl() {
        int code = 0;
        if (!SDL_WaitProcess(process, false, &code)) {
            SDL_KillProcess(process, true);
            SDL_WaitProcess(process, true, &code);
        }
        SDL_DestroyProcess(process);
    }
};

Program::Program(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

Program::Program(Program&&) noexcept = default;
Program& Program::operator=(Program&&) noexcept = default;
Program::~Program() = default;

Result<Program> Program::start(const std::filesystem::path& file, const std::vector<std::string>& arguments) {
    // Said here, because what the system answers does not name the file.
    std::error_code none;
    if (!std::filesystem::is_regular_file(file, none)) {
        return fail("{}: there is no such program", path_to_utf8(file));
    }
    const std::string name = path_to_utf8(std::filesystem::absolute(file, none));
    std::vector<const char*> words{name.c_str()};
    for (const std::string& argument : arguments) {
        words.push_back(argument.c_str());
    }
    words.push_back(nullptr);
    const SDL_PropertiesID wanted = SDL_CreateProperties();
    SDL_SetPointerProperty(wanted, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, static_cast<void*>(words.data()));
    SDL_Process* process = SDL_CreateProcessWithProperties(wanted);
    SDL_DestroyProperties(wanted);
    if (process == nullptr) {
        return fail("{} did not start: {}", name, SDL_GetError());
    }
    return Program(std::make_unique<Impl>(process));
}

std::optional<int> Program::ended() const {
    int code = 0;
    return SDL_WaitProcess(impl_->process, false, &code) ? std::optional(code) : std::nullopt;
}

} // namespace nr::platform
