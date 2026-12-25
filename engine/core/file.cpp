#include "core/file.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <format>
#include <fstream>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace nr {
namespace {

template <class Container>
Result<Container> read_all(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        std::error_code ec;
        const char* reason = std::filesystem::exists(path, ec) ? "cannot be opened" : "does not exist";
        return fail("file '{}' {}", path_to_utf8(path), reason);
    }
    Container data;
    stream.seekg(0, std::ios::end);
    data.resize(static_cast<size_t>(stream.tellg()));
    stream.seekg(0, std::ios::beg);
    stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!stream) {
        return fail("reading file '{}' failed", path_to_utf8(path));
    }
    return data;
}

int process_id() {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

} // namespace

std::filesystem::path path_from_utf8(std::string_view utf8) {
    return std::filesystem::path(
        std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

Result<std::string> read_text(const std::filesystem::path& path) {
    return read_all<std::string>(path);
}

Result<std::vector<std::byte>> read_bytes(const std::filesystem::path& path) {
    return read_all<std::vector<std::byte>>(path);
}

Result<void> write_atomic(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return fail("cannot create folder '{}': {}", path_to_utf8(path.parent_path()), ec.message());
        }
    }
    // Another process or thread may be writing the same file: each has its own.
    static std::atomic<uint32_t> count = 0;
    std::filesystem::path temp = path;
    temp += std::format(".{}-{}.tmp", process_id(), count.fetch_add(1));
    {
        std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        stream.close();
        if (!stream) {
            std::filesystem::remove(temp, ec);
            return fail("cannot write file '{}'", path_to_utf8(temp));
        }
    }
    std::filesystem::rename(temp, path, ec); // replaces the target, also on Windows
    if (ec) {
        std::filesystem::remove(temp, ec);
        return fail("cannot replace '{}': {}", path_to_utf8(path), ec.message());
    }
    return {};
}

Result<void> write_text_atomic(const std::filesystem::path& path, std::string_view text) {
    return write_atomic(path, std::as_bytes(std::span(text.data(), text.size())));
}

std::filesystem::path program_folder() {
#ifdef _WIN32
    std::wstring name(MAX_PATH, L'\0');
    while (true) {
        const DWORD size = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
        if (size == 0) {
            return {};
        }
        if (size < name.size()) {
            name.resize(size);
            return std::filesystem::path(name).parent_path();
        }
        name.resize(name.size() * 2); // it did not fit
    }
#else
    std::error_code ec;
    return std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

std::filesystem::path find_upwards(std::filesystem::path from, const std::filesystem::path& what) {
    while (!from.empty()) {
        std::error_code ec;
        if (std::filesystem::exists(from / what, ec)) {
            return from;
        }
        std::filesystem::path parent = from.parent_path();
        if (parent == from) {
            break;
        }
        from = std::move(parent);
    }
    return {};
}

void enter_project_folder() {
    const std::filesystem::path mark = path_from_utf8("assets/scenes");
    std::error_code ec;
    if (std::filesystem::exists(mark, ec)) {
        return;
    }
    if (const std::filesystem::path project = find_upwards(program_folder(), mark); !project.empty()) {
        std::filesystem::current_path(project, ec);
    }
}

} // namespace nr
