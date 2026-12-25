#include "ui/ui.h"

#include "core/assert.h"
#include "core/file.h"
#include "core/log.h"
#include "render/renderer.h"
#include "ui/rml_data.h"
#include "ui/rml_problems.h"
#include "ui/rml_render.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementInstancer.h>
#include <RmlUi/Core/Factory.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/SystemInterface.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>
#include <optional>
#include <unordered_set>
#include <utility>

namespace nr::ui {

namespace {

// The name every document gives to its data: <body data-model="data">.
constexpr const char* kModel = "data";

// Files by their logical path, whole in memory while they are read.
class Files final : public Rml::FileInterface {
public:
    explicit Files(std::filesystem::path assets)
        : assets_(std::move(assets)) {}

    Rml::FileHandle Open(const Rml::String& path) override {
        Result<std::vector<std::byte>> bytes = read_bytes(assets_ / path_from_utf8(path));
        if (!bytes) {
            return 0; // RmlUi says which
        }
        return reinterpret_cast<Rml::FileHandle>(new File{.bytes = *std::move(bytes)});
    }

    void Close(Rml::FileHandle handle) override { const std::unique_ptr<File> gone(&file_at(handle)); }

    size_t Read(void* buffer, size_t size, Rml::FileHandle handle) override {
        File& file = file_at(handle);
        const size_t count = std::min(size, file.bytes.size() - file.position);
        if (count > 0) {
            std::memcpy(buffer, file.bytes.data() + file.position, count);
        }
        file.position += count;
        return count;
    }

    bool Seek(Rml::FileHandle handle, long offset, int origin) override {
        File& file = file_at(handle);
        const auto size = static_cast<int64_t>(file.bytes.size());
        int64_t start = 0;
        if (origin == SEEK_CUR) {
            start = static_cast<int64_t>(file.position);
        } else if (origin == SEEK_END) {
            start = size;
        }
        const int64_t target = start + offset;
        if (target < 0 || target > size) {
            return false;
        }
        file.position = static_cast<size_t>(target);
        return true;
    }

    size_t Tell(Rml::FileHandle handle) override { return file_at(handle).position; }

private:
    struct File {
        std::vector<std::byte> bytes;
        size_t position = 0;
    };

    static File& file_at(Rml::FileHandle handle) {
        return *reinterpret_cast<File*>(handle); // NOLINT(performance-no-int-to-ptr): RmlUi's handles
    }

    std::filesystem::path assets_;
};

// RmlUi's messages: the reasons to refuse a document while it is opened, and the log after that.
class System final : public Rml::SystemInterface {
public:
    double GetElapsedTime() override { return seconds; }

    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type == Rml::Log::LT_INFO || type == Rml::Log::LT_DEBUG || type == Rml::Log::LT_ALWAYS) {
            log::debug("ui", "{}", message);
            return true;
        }
        if (collected) {
            collected->push_back(message);
        } else if (std::string text = located(message, document, {}); logged_.insert(text).second) {
            log::error("ui", "{}", text); // once, not in every frame
        }
        return true;
    }

    // Every message since `collected` was set, with its place in the document.
    std::vector<std::string> problems(std::string_view source) const {
        std::vector<std::string> whole;
        for (const std::string& message : *collected) {
            // An expression comes in three: what is wrong, the text in quotes, and an arrow under it.
            const size_t start = message.find_first_not_of(' ');
            if (start == std::string::npos || message[start] == '^') {
                continue;
            }
            if (start > 0 && !whole.empty()) {
                std::string quoted = message.substr(start);
                std::ranges::replace(quoted, '"', '\'');
                whole.back() += " in " + quoted;
            } else {
                whole.push_back(message);
            }
        }
        std::vector<std::string> result;
        for (const std::string& message : whole) {
            std::string text = located(message, document, source);
            if (std::ranges::find(result, text) == result.end()) {
                result.push_back(std::move(text));
            }
        }
        return result;
    }

    double seconds = 0.0;
    std::string document = "ui"; // the one being opened or drawn
    std::optional<std::vector<std::string>> collected;

private:
    std::unordered_set<std::string> logged_;
};

// The body of a document, which counts how often it was laid out.
class Body final : public Rml::ElementDocument {
public:
    explicit Body(const Rml::String& name)
        : ElementDocument(name) {}

    uint64_t layouts = 0;

protected:
    void OnLayout() override { ++layouts; }
};

} // namespace

struct Ui::State {
    explicit State(const Desc& desc)
        : files(desc.assets)
        , render(desc.cooked, desc.renderer)
        , assets(desc.assets) {}

    System system;
    Files files;
    RmlRender render;
    Rml::ElementInstancerGeneric<Body> body;
    std::filesystem::path assets;
    uint64_t opened = 0; // names the contexts
    uint32_t alive = 0;
};

struct Document::State {
    struct Variable {
        std::string name;
        json::Value value;
    };

    Ui::State& ui;
    std::string path;
    std::string context_name;
    Place place;
    Rml::Context* context = nullptr;
    Rml::DataModelHandle model;
    Body* body = nullptr;
    // RmlUi keeps pointers to the values.
    std::vector<std::unique_ptr<Variable>> variables;

    State(Ui::State& owner, std::string_view name)
        : ui(owner)
        , path(name)
        , context_name(std::format("{} {}", name, owner.opened++)) {
        ++ui.alive;
    }

    State(const State&) = delete;
    State& operator=(const State&) = delete;

    ~State() {
        if (context != nullptr) {
            Rml::RemoveContext(context_name);
        }
        --ui.alive;
    }

    void apply_place() const {
        context->SetDimensions({std::max(place.width, 1), std::max(place.height, 1)});
        context->SetDensityIndependentPixelRatio(place.scale);
    }

    void draw(render::UiLayer& out) {
        ui.system.document = path;
        ui.render.begin(out, place.x, place.y,
                        {.left = place.x,
                         .top = place.y,
                         .right = place.x + place.width,
                         .bottom = place.y + place.height});
        context->Update();
        context->Render();
        ui.render.end();
    }
};

Document::Document(std::unique_ptr<State> state)
    : state_(std::move(state)) {}

Document::~Document() = default;

void Document::set_data(const json::Value& data) {
    NR_ASSERT(data.members.size() == state_->variables.size(),
              "'{}' was opened with {} members of data, and now there are {}", state_->path,
              state_->variables.size(), data.members.size());
    for (const std::unique_ptr<State::Variable>& variable : state_->variables) {
        const json::Value* value = data.find(variable->name);
        NR_ASSERT(value != nullptr && value->type == variable->value.type,
                  "'{}' was opened with '{}' as {}, and now it is {}", state_->path, variable->name,
                  json::describe(variable->value.type),
                  value == nullptr ? "missing" : json::describe(value->type));
        if (!json::same(*value, variable->value)) {
            variable->value = *value;
            state_->model.DirtyVariable(variable->name);
        }
    }
}

void Document::place(const Place& place) {
    if (place != state_->place) {
        state_->place = place;
        state_->apply_place();
    }
}

void Document::draw(render::UiLayer& out) {
    if (state_->place.width > 0 && state_->place.height > 0) {
        state_->draw(out);
    }
}

Work Document::work() const {
    return {.layouts = state_->body->layouts, .geometries = state_->ui.render.geometries()};
}

Ui::Ui(std::unique_ptr<State> state)
    : state_(std::move(state)) {}

Result<std::unique_ptr<Ui>> Ui::create(const Desc& desc) {
    NR_ASSERT(Rml::GetSystemInterface() == nullptr, "there is already a ui::Ui in this process");
    auto state = std::make_unique<State>(desc);
    Rml::SetSystemInterface(&state->system);
    Rml::SetFileInterface(&state->files);
    Rml::SetRenderInterface(&state->render);
    if (!Rml::Initialise()) {
        return fail("the interface could not start; the log says why");
    }
    Rml::Factory::RegisterElementInstancer("body", &state->body);
    return std::unique_ptr<Ui>(new Ui(std::move(state)));
}

uint64_t Ui::letters() const {
    return state_->render.letters();
}

Ui::~Ui() {
    NR_ASSERT(state_->alive == 0, "{} documents are still open", state_->alive);
    Rml::Shutdown();
}

void Ui::begin_frame(float seconds) {
    state_->system.seconds += static_cast<double>(seconds);
    state_->render.release_textures();
}

bool Ui::reload_picture(std::string_view path) {
    return Rml::ReleaseTexture(std::string(path));
}

Result<std::unique_ptr<Document>> Ui::open(std::string_view path, const json::Value& data,
                                           const Place& place) {
    NR_ASSERT(data.is(json::Type::Object), "a document shows the members of an object, not {}",
              json::describe(data.type));
    const Result<std::string> source = read_text(state_->assets / path_from_utf8(path));
    if (!source) {
        return std::unexpected(source.error());
    }
    // What was read before may have changed, and says nothing again about what is wrong in it.
    Rml::Factory::ClearStyleSheetCache();
    Rml::Factory::ClearTemplateCache();

    System& system = state_->system;
    system.document = path;
    system.collected.emplace();
    auto document = std::make_unique<Document::State>(*state_, path);
    document->place = place;
    document->context =
        Rml::CreateContext(document->context_name, {std::max(place.width, 1), std::max(place.height, 1)});
    NR_ASSERT(document->context != nullptr, "the name '{}' is taken", document->context_name);
    document->apply_place();
    Rml::DataModelConstructor model = document->context->CreateDataModel(kModel);
    for (const json::Member& member : data.members) {
        auto& variable = document->variables.emplace_back(
            std::make_unique<Document::State::Variable>(member.key, member.value));
        model.BindCustomDataVariable(variable->name, variable_of(variable->value));
    }
    document->model = model.GetModelHandle();
    Rml::ElementDocument* body = document->context->LoadDocument(std::string(path));
    if (body != nullptr) {
        document->body = static_cast<Body*>(body); // every document is made by State::body
        body->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        // Pictures, letters and what the engine cannot draw only show up here.
        render::UiLayer unseen;
        document->draw(unseen);
    }
    std::vector<std::string> problems = system.problems(*source);
    system.collected.reset();
    if (body == nullptr && problems.empty()) {
        problems.push_back(
            std::format("{}: this is not a document; it needs <rml>, <head> and <body>", path));
    }
    if (!problems.empty()) {
        std::string message;
        for (const std::string& problem : problems) {
            message += (message.empty() ? "" : "\n") + problem;
        }
        return std::unexpected(Error{.message = std::move(message), .context = {}});
    }
    return std::unique_ptr<Document>(new Document(std::move(document)));
}

} // namespace nr::ui
