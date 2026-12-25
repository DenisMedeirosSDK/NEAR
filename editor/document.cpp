#include "editor/document.h"

#include "core/assert.h"
#include "core/file.h"
#include "sim/scene.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <system_error>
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

std::vector<Document::Citation> Document::citations(std::string_view entity) const {
    // From the World, because a prefab may cite it too.
    std::vector<Citation> found;
    const Entity cited = world_->find(entity);
    for (const json::Member& other : scene_.find("entities")->members) {
        const Entity from = world_->find(other.key);
        for (const ComponentType& type : schema_.components.types()) {
            if (from == cited || !type.has(world_->registry, from) ||
                std::ranges::none_of(type.fields,
                                     [](const auto& field) { return field.kind == data::Kind::Entity; })) {
                continue;
            }
            const json::Value values =
                type.write(world_->registry, from, data::WriteContext{.references = world_.get()});
            for (const data::FieldType& field : type.fields) {
                const json::Value* value = values.find(field.name);
                if (field.kind == data::Kind::Entity && value->is(json::Type::String) &&
                    value->text == entity) {
                    found.push_back({.entity = other.key, .component = type.name, .field = field.name});
                }
            }
        }
    }
    return found;
}

std::string Document::free_name(std::string_view base) const {
    if (world_->find(base) == kNoEntity) {
        return std::string(base);
    }
    const size_t digits = base.size() - (base.find_last_not_of("0123456789") + 1);
    const std::string_view stem = base.substr(0, base.size() - digits);
    // More digits than any number of entities: part of the name.
    const bool counts = digits > 0 && digits <= 6 && !stem.empty();
    int number = 1;
    if (counts) {
        std::from_chars(base.data() + stem.size(), base.data() + base.size(), number);
    }
    for (;;) {
        ++number;
        std::string name =
            counts ? std::format("{}{:0{}}", stem, number, digits) : std::format("{}_{:02}", base, number);
        if (world_->find(name) == kNoEntity) {
            return name;
        }
    }
}

std::vector<std::string> Document::files_for(std::string_view field) const {
    const std::filesystem::path& root = assets_->root();
    std::error_code none;
    std::filesystem::path folder = root / std::format("{}s", field);
    if (!std::filesystem::is_directory(folder, none)) {
        folder = root;
    }
    std::vector<std::string> files;
    for (std::filesystem::recursive_directory_iterator at(folder, none), end; !none && at != end;
         at.increment(none)) {
        std::string path = path_to_utf8(at->path().lexically_relative(root));
        std::ranges::replace(path, '\\', '/');
        if (at->is_regular_file(none) && !path.starts_with('_')) {
            files.push_back(std::move(path));
        }
    }
    std::ranges::sort(files);
    return files;
}

Result<void> Document::create(std::string_view entity, json::Value components) {
    if (entity.empty()) {
        return fail("an entity needs a name");
    }
    if (world_->find(entity) != kNoEntity) {
        return fail("{}: there is already an entity '{}'", path_, entity);
    }
    json::Value scene = scene_;
    scene.find("entities")->add(std::string(entity), std::move(components));
    return change(scene, std::format("criar {}", entity), kAlone);
}

Result<std::string> Document::duplicate(std::string_view entity) {
    const json::Value* components = scene_.find("entities")->find(entity);
    if (components == nullptr) {
        return fail("{}: there is no entity '{}'", path_, entity);
    }
    std::string name = free_name(entity);
    json::Value scene = scene_;
    scene.find("entities")->add(name, *components);
    return change(scene, std::format("duplicar {}", entity), kAlone).transform([&] { return name; });
}

Result<void> Document::rename(std::string_view from, std::string_view to) {
    if (from == to) {
        return {};
    }
    if (to.empty()) {
        return fail("an entity needs a name");
    }
    if (world_->find(to) != kNoEntity) {
        return fail("{}: there is already an entity '{}'", path_, to);
    }
    json::Value scene = scene_;
    std::vector<json::Member>& entities = scene.find("entities")->members;
    const auto found = std::ranges::find(entities, from, &json::Member::key);
    if (found == entities.end()) {
        return fail("{}: there is no entity '{}'", path_, from);
    }
    for (const Citation& citation : citations(from)) {
        const Result<json::Value*> in = component(scene, citation.entity, citation.component);
        if (!in) {
            return std::unexpected(in.error());
        }
        set_member(**in, citation.field, json::Value::from_string(std::string(to)));
    }
    // Itself too, if it cites itself.
    for (json::Member& in : found->value.members) {
        const ComponentType* type = schema_.components.find(in.key);
        for (json::Member& field : in.value.members) {
            if (type != nullptr && field.value.is(json::Type::String) && field.value.text == from &&
                std::ranges::any_of(type->fields, [&](const auto& known) {
                    return known.kind == data::Kind::Entity && known.name == field.key;
                })) {
                field.value.text = to;
            }
        }
    }
    found->key = to;
    return change(scene, std::format("renomear {} para {}", from, to), kAlone);
}

Result<void> Document::erase(std::string_view entity) {
    if (world_->find(entity) == kNoEntity) {
        return fail("{}: there is no entity '{}'", path_, entity);
    }
    if (const std::vector<Citation> by = citations(entity); !by.empty()) {
        std::string all;
        for (const Citation& citation : by) {
            all += std::format("{}{}: {}.{}", all.empty() ? "" : ", ", citation.entity, citation.component,
                               citation.field);
        }
        return fail("'{}' is cited by {}", entity, all);
    }
    json::Value scene = scene_;
    std::erase_if(scene.find("entities")->members,
                  [&](const json::Member& member) { return member.key == entity; });
    return change(scene, std::format("apagar {}", entity), kAlone);
}

Result<void> Document::add_component(std::string_view entity, std::string_view name) {
    const Entity found = world_->find(entity);
    const ComponentType* type = schema_.components.find(name);
    if (found == kNoEntity) {
        return fail("{}: there is no entity '{}'", path_, entity);
    }
    if (type == nullptr) {
        return fail("unknown component '{}'; accepted: {}", name, schema_.components.names());
    }
    if (type->has(world_->registry, found)) {
        return fail("{}: entity '{}' already has '{}'", path_, entity, name);
    }
    json::Value scene = scene_;
    json::Value& components = *scene.find("entities")->find(entity);
    const std::string label = std::format("{}: pôr {}", entity, name);
    // The one of the prefab, if it was taken out.
    const bool back = from_prefab(entity, name);
    set_member(components, name, back ? json::Value::object() : type->start);
    Result<void> done = change(scene, label, kAlone);
    if (done || back) {
        return done;
    }
    // It may need a file, such as the effect of an emitter: any will do, to be chosen later.
    bool filled = false;
    for (const data::FieldType& field : type->fields) {
        if (field.kind == data::Kind::Asset) {
            if (const std::vector<std::string> files = files_for(field.name); !files.empty()) {
                set_member(*components.find(name), field.name, json::Value::from_string(files.front()));
                filled = true;
            }
        }
    }
    return filled ? change(scene, label, kAlone) : done;
}

Result<void> Document::remove_component(std::string_view entity, std::string_view name) {
    json::Value scene = scene_;
    if (const Result<json::Value*> found = component(scene, entity, name); !found) {
        return std::unexpected(found.error());
    }
    json::Value& components = *scene.find("entities")->find(entity);
    if (from_prefab(entity, name)) {
        set_member(components, name, json::Value::null());
    } else {
        std::erase_if(components.members, [&](const json::Member& member) { return member.key == name; });
    }
    return change(scene, std::format("{}: tirar {}", entity, name), kAlone);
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
