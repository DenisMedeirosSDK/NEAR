#include "net/data_hash.h"

#include "core/file.h"
#include "core/hash.h"

#include <map>
#include <string>
#include <system_error>

namespace nr::net {

namespace {

// With forward slashes, the same on every system.
std::string name_of(const std::filesystem::path& path) {
    std::string name;
    for (const std::filesystem::path& part : path) {
        name += "/" + path_to_utf8(part);
    }
    return name;
}

} // namespace

Result<uint64_t> data_hash(const std::filesystem::path& assets) {
    std::map<std::string, std::filesystem::path> files; // the folders list them in any order
    for (const char* folder : {"prefabs", "scenes"}) {
        std::error_code error;
        std::filesystem::recursive_directory_iterator entry(assets / folder, error);
        for (; !error && entry != std::filesystem::recursive_directory_iterator(); entry.increment(error)) {
            if (entry->path().extension() == ".json") {
                files.emplace(name_of(entry->path().lexically_relative(assets)), entry->path());
            }
        }
        if (error) {
            return fail("cannot list {}: {}", path_to_utf8(assets / folder), error.message());
        }
    }
    uint64_t hash = 0;
    for (const auto& [name, path] : files) {
        Result<std::string> text = read_text(path);
        if (!text) {
            return std::unexpected(std::move(text).error());
        }
        hash = hash_string(*text, hash_string(name, hash));
    }
    return hash;
}

} // namespace nr::net
