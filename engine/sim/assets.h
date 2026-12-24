#pragma once

// Source assets the simulation reads by logical path ("prefabs/crate.json"), relative to the assets folder.
// Cached after the first read.

#include "core/error.h"
#include "data/json.h"

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace nr {

class Assets {
public:
    explicit Assets(std::filesystem::path root);

    const std::filesystem::path& root() const { return root_; }

    // The "components" object of a prefab file: {"version": 1, "components": {...}}.
    Result<const json::Value*> prefab_components(std::string_view path);

    // Whether this prefab was read, so a change in its file matters.
    bool uses_prefab(std::string_view path) const { return prefabs_.contains(path); }

    // Error when there is no such file. Files found once are not looked for again.
    Result<void> check_file(std::string_view path);

    // Logical paths are relative, with forward slashes and without "..": the same on every machine.
    static Result<void> check_path(std::string_view path);

private:
    std::filesystem::path root_;
    std::map<std::string, json::Value, std::less<>> prefabs_;
    std::set<std::string, std::less<>> found_;
};

} // namespace nr
