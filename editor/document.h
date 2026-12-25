#pragma once

// A scene file open for editing. It is a World that never ticks, so a change goes through the same reader as
// the file, with the same rules and messages, and the text comes from the same writer as everywhere else.
//
//   nr::Result<Document> scene = Document::open(game::make_schema(), "assets", "scenes/arena.json");
//   scene->set("crown", "transform", "position", value);
//   scene->undo();
//   scene->save();

#include "core/error.h"
#include "data/json.h"
#include "sim/world.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace nr::editor {

// Dragging something makes many changes, and one undo takes back all of those with the same number, which
// comes from Document::new_gesture() when the drag begins.
using Gesture = uint64_t;
inline constexpr Gesture kAlone = 0;

// What refresh() found in the file.
enum class Disk : uint8_t {
    Same,
    Reloaded, // it was another, and now the document is that one
    Conflict  // it is another, and the document has changes that are not in it: take_disk() or keep_mine()
};

class Document {
public:
    // `path` is logical, like in scenes: "scenes/arena.json".
    static Result<Document> open(Schema schema, const std::filesystem::path& assets, std::string path);

    const std::string& path() const { return path_; }

    // Where it is, with the folder of the assets.
    std::filesystem::path file() const;

    // Replaced by another one at every change: do not keep it.
    const World& world() const { return *world_; }

    // Another number whenever world() is another one.
    uint64_t revision() const { return revision_; }

    // Every component there is. Unlike the one of world(), it stays.
    const ComponentTable& components() const { return schema_.components; }

    // Whether the entity has the component because its prefab does.
    bool from_prefab(std::string_view entity, std::string_view component) const;

    // What save() writes.
    const std::string& text() const { return history_[now_].text; }

    // The scene as in the file: only what differs from the prefabs and from the defaults.
    const json::Value& scene() const { return scene_; }

    // For a drag that begins.
    Gesture new_gesture() { return ++gestures_; }

    // A change that the scene's reader refuses changes nothing, and the error says why.
    Result<void> set(std::string_view entity, std::string_view component, std::string_view field,
                     json::Value value, Gesture gesture = kAlone);
    // Back to what the prefab says or, without one, to the default. Nothing happens when it is there already.
    Result<void> reset(std::string_view entity, std::string_view component, std::string_view field);

    // All of the changes below are refused when what is left would not be a scene, and the error says why.

    // `components` as in the file, with "prefab" if it has one.
    Result<void> create(std::string_view entity, json::Value components);
    // The answer is the name of the new one.
    Result<std::string> duplicate(std::string_view entity);
    // Whoever cites it cites the new name.
    Result<void> rename(std::string_view from, std::string_view to);
    // Refused while another entity cites it; the error says which.
    Result<void> erase(std::string_view entity);
    Result<void> add_component(std::string_view entity, std::string_view component);
    // Also one of the prefab: the scene then says that this entity goes without it.
    Result<void> remove_component(std::string_view entity, std::string_view component);

    // `base` or, when there is one already, the next number: "crate_01" gives "crate_02".
    std::string free_name(std::string_view base) const;

    // Files that fit a field: for "material", those in materials/; all of them when there is no such folder.
    std::vector<std::string> files_for(std::string_view field) const;

    // What the next undo() or redo() is about, such as "crown: transform.position"; empty when there is none.
    std::string_view undo_label() const;
    std::string_view redo_label() const;
    Result<void> undo();
    Result<void> redo();

    // Whether save() has something to write.
    bool changed() const { return text() != saved_; }

    // Writes the file, unless nothing changed. Fails, and writes nothing, when somebody else changed it since
    // it was read.
    Result<void> save();

    // Somebody may have written the file. What was undone and what can be undone stay, and the new file is
    // one more change. Error when the file is not valid: the document stays as it was, and save() refuses to
    // write over that file.
    Result<Disk> refresh();
    // The document becomes what is in the file. undo() brings back what it was.
    Result<void> take_disk();
    // The next save() writes over what is in the file.
    Result<void> keep_mine();
    // A prefab changed. False when the scene does not use it. On error, the old one stays.
    Result<bool> reload_prefab(std::string_view path);

private:
    struct Moment {
        std::string label; // of the change that led here
        std::string text;
        Gesture gesture = kAlone;
    };

    Document(Schema schema, const std::filesystem::path& assets, std::string path);

    // The member of the scene, after checking that the World has the component.
    Result<json::Value*> component(json::Value& scene, std::string_view entity, std::string_view name) const;

    // The fields of others that hold the entity.
    struct Citation {
        std::string entity;
        std::string component;
        std::string field;
    };

    std::vector<Citation> citations(std::string_view entity) const;

    // Everything that changes the document ends here. On error it stays as it was.
    Result<void> load(const json::Value& scene);
    Result<void> change(const json::Value& scene, std::string label, Gesture gesture);
    void remember(Moment moment);
    Result<void> go_to(size_t moment);
    void forget_oldest();

    Schema schema_;
    std::unique_ptr<Assets> assets_; // the World points at it
    std::string path_;
    std::unique_ptr<World> world_;
    uint64_t revision_ = 0;
    Gesture gestures_ = kAlone;
    json::Value scene_;
    std::vector<Moment> history_;
    size_t now_ = 0;
    std::string saved_; // the canonical text of what is in the file
    std::string disk_;  // the file as it was read or written, byte by byte
};

} // namespace nr::editor
