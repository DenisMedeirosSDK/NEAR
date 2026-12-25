// Documents without the game: their examples, and opening all of them to see what is wrong.

#include "core/file.h"
#include "ui/ui.h"

#include <algorithm>
#include <system_error>

namespace nr::ui {

namespace {

// Problems with one line each.
void add_lines(std::vector<std::string>& to, std::string_view text) {
    while (!text.empty()) {
        const size_t end = std::min(text.find('\n'), text.size());
        if (end > 0) {
            to.emplace_back(text.substr(0, end));
        }
        text.remove_prefix(std::min(end + 1, text.size()));
    }
}

} // namespace

Result<json::Value> example_data(const std::filesystem::path& assets, std::string_view path) {
    const std::string name = path_to_utf8(path_from_utf8(path).replace_extension(".json"));
    const std::filesystem::path file = assets / path_from_utf8(name);
    std::error_code error;
    if (!std::filesystem::exists(file, error)) {
        return json::Value::object();
    }
    const Result<std::string> text = read_text(file);
    if (!text) {
        return std::unexpected(text.error());
    }
    return json::parse(*text, name);
}

std::vector<std::string> check_documents(const std::filesystem::path& assets,
                                         const std::filesystem::path& cooked) {
    std::vector<std::string> problems;
    std::vector<std::string> documents;
    std::error_code error;
    const std::filesystem::path folder = assets / "ui";
    if (!std::filesystem::exists(folder, error)) {
        return problems;
    }
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder, error)) {
        if (entry.is_regular_file() && entry.path().extension() == ".rml") {
            documents.push_back(path_to_utf8(entry.path().lexically_relative(assets)));
        }
    }
    if (error) {
        problems.push_back("cannot list " + path_to_utf8(folder) + ": " + error.message());
        return problems;
    }
    std::ranges::sort(documents);
    const Result<std::unique_ptr<Ui>> ui = Ui::create({.assets = assets, .cooked = cooked});
    if (!ui) {
        add_lines(problems, ui.error().to_string());
        return problems;
    }
    for (const std::string& path : documents) {
        const Result<json::Value> data = example_data(assets, path);
        if (!data) {
            add_lines(problems, data.error().to_string());
            continue;
        }
        const Result<std::unique_ptr<Document>> document =
            (*ui)->open(path, *data, {.width = 1920, .height = 1080});
        if (!document) {
            add_lines(problems, document.error().message);
        }
    }
    return problems;
}

} // namespace nr::ui
