#include "editor/document.h"

#include "core/assert.h"
#include "core/file.h"
#include "sim/scene.h"

#include <format>
#include <utility>

namespace nr::editor {

namespace {

// Of texts, in the history: thousands of steps of any scene there is.
constexpr size_t kHistoryBytes = size_t{64} << 20;

void set_member(json::Value& object, std::string_view key, json::Value value) {
    if (json::Value* existing = object.find(key)) {
        *existing = std::move(value);
    } else {
        object.add(std::string(key), std::move(value));
    }
}

} // namespace

Document::Document(Schema schema, const std::filesystem::path& assets, std::string path)
    : schema_(std::move(schema))
    , assets_(std::make_unique<Assets>(assets))
    , path_(std::move(path)) {}

std::filesystem::path Document::file() const {
    return assets_->root() / path_from_utf8(path_);
}

Result<Document> Document::open(Schema schema, const std::filesystem::path& assets, std::string path) {
    if (Result<void> logical = Assets::check_path(path); !logical) {
        return std::unexpected(std::move(logical).error());
    }
    Document document(std::move(schema), assets, std::move(path));
    Result<std::string> text = read_text(document.file());
    if (!text) {
        return std::unexpected(std::move(text).error());
    }
    const Result<json::Value> scene = json::parse(*text, document.path_);
    if (!scene) {
        return std::unexpected(scene.error());
    }
    if (Result<void> loaded = document.load(*scene); !loaded) {
        return std::unexpected(std::move(loaded).error());
    }
    document.disk_ = *std::move(text);
    document.saved_ = json::write(document.scene_);
    document.history_.push_back({.label = {}, .text = document.saved_, .gesture = kAlone});
    return document;
}

bool Document::from_prefab(std::string_view entity, std::string_view component) const {
    const Entity found = world_->find(entity);
    const auto* prefab = found != kNoEntity ? world_->registry.try_get<PrefabRef>(found) : nullptr;
    if (prefab == nullptr) {
        return false;
    }
    const Result<const json::Value*> components = assets_->prefab_components(prefab->path);
    return components && (*components)->find(component) != nullptr;
}

Result<json::Value*> Document::component(json::Value& scene, std::string_view entity,
                                         std::string_view name) const {
    const Entity found = world_->find(entity);
    if (found == kNoEntity) {
        return fail("{}: there is no entity '{}'", path_, entity);
    }
    const ComponentType* type = world_->components().find(name);
    if (type == nullptr) {
        return fail("unknown component '{}'; accepted: {}", name, world_->components().names());
    }
    if (!type->has(world_->registry, found)) {
        return fail("{}: entity '{}' has no component '{}'", path_, entity, name);
    }
    json::Value* components = scene.find("entities")->find(entity);
    NR_ASSERT(components != nullptr, "entity '{}' is in the World and not in the scene", entity);
    json::Value* value = components->find(name);
    // Not in the scene when it is as in the prefab.
    return value != nullptr ? value : &components->add(std::string(name), json::Value::object());
}

Result<void> Document::set(std::string_view entity, std::string_view component_name, std::string_view field,
                           json::Value value, Gesture gesture) {
    json::Value scene = scene_;
    const Result<json::Value*> found = component(scene, entity, component_name);
    if (!found) {
        return std::unexpected(found.error());
    }
    set_member(**found, field, std::move(value));
    return change(scene, std::format("{}: {}.{}", entity, component_name, field), gesture);
}

Result<void> Document::reset(std::string_view entity, std::string_view component_name,
                             std::string_view field) {
    json::Value scene = scene_;
    const Result<json::Value*> found = component(scene, entity, component_name);
    if (!found) {
        return std::unexpected(found.error());
    }
    std::erase_if((*found)->members, [&](const json::Member& member) { return member.key == field; });
    return change(scene, std::format("{}: {}.{}", entity, component_name, field), kAlone);
}

Result<void> Document::load(const json::Value& scene) {
    auto world = std::make_unique<World>(schema_);
    world->assets = assets_.get();
    if (Result<void> loaded = load_scene(*world, scene, path_); !loaded) {
        return loaded;
    }
    scene_ = save_scene(*world);
    world_ = std::move(world);
    ++revision_;
    return {};
}

Result<void> Document::change(const json::Value& scene, std::string label, Gesture gesture) {
    if (Result<void> loaded = load(scene); !loaded) {
        return loaded;
    }
    std::string text = json::write(scene_);
    if (text == history_[now_].text) {
        return {};
    }
    if (gesture != kAlone && history_[now_].gesture == gesture) {
        history_.resize(now_ + 1);
        history_[now_].text = std::move(text);
    } else {
        remember({.label = std::move(label), .text = std::move(text), .gesture = gesture});
    }
    return {};
}

void Document::remember(Moment moment) {
    history_.resize(now_ + 1); // what was undone is no longer ahead
    history_.push_back(std::move(moment));
    ++now_;
    forget_oldest();
}

void Document::forget_oldest() {
    size_t bytes = 0;
    for (const Moment& moment : history_) {
        bytes += moment.text.size();
    }
    while (bytes > kHistoryBytes && now_ > 1) {
        bytes -= history_.front().text.size();
        history_.erase(history_.begin());
        --now_;
    }
}

Result<void> Document::go_to(size_t moment) {
    const Result<json::Value> scene = json::parse(history_[moment].text, path_);
    NR_ASSERT(scene, "the history has a text that is not JSON: {}", scene ? "" : scene.error().to_string());
    // It was valid when it was made, but an asset it uses may be gone.
    if (Result<void> loaded = load(*scene); !loaded) {
        return loaded;
    }
    now_ = moment;
    return {};
}

std::string_view Document::undo_label() const {
    return now_ > 0 ? history_[now_].label : std::string_view{};
}

std::string_view Document::redo_label() const {
    return now_ + 1 < history_.size() ? history_[now_ + 1].label : std::string_view{};
}

Result<void> Document::undo() {
    return now_ > 0 ? go_to(now_ - 1) : Result<void>{};
}

Result<void> Document::redo() {
    return now_ + 1 < history_.size() ? go_to(now_ + 1) : Result<void>{};
}

Result<void> Document::save() {
    if (!changed()) {
        return {};
    }
    const Result<std::string> there = read_text(file());
    if (!there) {
        return fail("{} was not saved: it can no longer be read: {}", path_, there.error().to_string());
    }
    if (*there != disk_) {
        return fail("{} was not saved: somebody changed it since it was opened", path_);
    }
    if (Result<void> written = write_text_atomic(file(), text()); !written) {
        return written;
    }
    disk_ = text();
    saved_ = text();
    return {};
}

Result<Disk> Document::refresh() {
    const Result<std::string> there = read_text(file());
    if (!there) {
        return std::unexpected(there.error());
    }
    if (*there == disk_) {
        return Disk::Same;
    }
    if (changed()) {
        return Disk::Conflict;
    }
    return take_disk().transform([] { return Disk::Reloaded; });
}

Result<void> Document::take_disk() {
    Result<std::string> there = read_text(file());
    if (!there) {
        return std::unexpected(std::move(there).error());
    }
    const Result<json::Value> scene = json::parse(*there, path_);
    if (!scene) {
        return std::unexpected(scene.error());
    }
    if (Result<void> loaded = load(*scene); !loaded) {
        return loaded;
    }
    disk_ = *std::move(there);
    saved_ = json::write(scene_);
    if (saved_ != text()) {
        remember({.label = "mudança em disco", .text = saved_, .gesture = kAlone});
    }
    return {};
}

Result<void> Document::keep_mine() {
    Result<std::string> there = read_text(file());
    if (!there) {
        return std::unexpected(std::move(there).error());
    }
    // Not valid is not the same as mine, so there is something to save.
    saved_ = format_scene(schema_, *assets_, *there, path_).value_or(std::string());
    disk_ = *std::move(there);
    return {};
}

Result<bool> Document::reload_prefab(std::string_view path) {
    if (!assets_->uses_prefab(path)) {
        return false;
    }
    // The World in use points at the old ones, so they go away only after it.
    std::unique_ptr<Assets> before = std::exchange(assets_, std::make_unique<Assets>(assets_->root()));
    if (Result<void> loaded = load(scene_); !loaded) {
        assets_ = std::move(before);
        return std::unexpected(std::move(loaded).error());
    }
    // What the scene says may now be the same as the prefab, and then it leaves the text: of both, so that
    // this alone is nothing to save.
    history_[now_].text = json::write(scene_);
    saved_ = format_scene(schema_, *assets_, disk_, path_).value_or(std::string());
    return true;
}

} // namespace nr::editor
