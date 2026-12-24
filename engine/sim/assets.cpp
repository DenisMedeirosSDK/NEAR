#include "sim/assets.h"

#include "core/file.h"

#include <format>
#include <utility>

namespace nr {

Assets::Assets(std::filesystem::path root)
    : root_(std::move(root)) {}

Result<void> Assets::check_path(std::string_view path) {
    if (path.empty() || path.front() == '/' || path.contains('\\') || path.contains(':') ||
        path.contains("..")) {
        return fail("'{}' is not a logical asset path; write it relative to assets/, with '/', as in "
                    "\"prefabs/crate.json\"",
                    path);
    }
    return {};
}

Result<void> Assets::check_file(std::string_view path) {
    if (found_.contains(path)) {
        return {};
    }
    if (Result<void> valid = check_path(path); !valid) {
        return valid;
    }
    if (!std::filesystem::is_regular_file(root_ / path_from_utf8(path))) {
        return fail("asset '{}' not found in {}", path, path_to_utf8(root_));
    }
    found_.emplace(path);
    return {};
}

Result<const json::Value*> Assets::prefab_components(std::string_view path) {
    if (const auto it = prefabs_.find(path); it != prefabs_.end()) {
        return &it->second;
    }
    if (Result<void> valid = check_path(path); !valid) {
        return std::unexpected(std::move(valid).error());
    }
    const std::filesystem::path file = root_ / path_from_utf8(path);
    if (!std::filesystem::is_regular_file(file)) {
        return fail("prefab '{}' not found in {}", path, path_to_utf8(root_));
    }
    Result<std::string> text = read_text(file);
    if (!text) {
        return std::unexpected(std::move(text).error());
    }
    const std::string source = std::string(path);
    Result<json::Value> parsed = json::parse(*text, source);
    if (!parsed) {
        return std::unexpected(std::move(parsed).error());
    }
    const json::Value* version = parsed->is(json::Type::Object) ? parsed->find("version") : nullptr;
    const json::Value* components = parsed->is(json::Type::Object) ? parsed->find("components") : nullptr;
    if (version == nullptr || !version->integer || version->whole != 1 || components == nullptr ||
        !components->is(json::Type::Object) || parsed->members.size() != 2) {
        return fail("{}: a prefab is {{\"version\": 1, \"components\": {{...}}}}", source);
    }
    json::Value kept = *components;
    return &prefabs_.emplace(source, std::move(kept)).first->second;
}

} // namespace nr
