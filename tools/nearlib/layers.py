"""Module dependency rules from docs/ARQUITETURA.md, section 2.2. Change both together."""

# Engine module -> engine modules it may include. The simulation side never reaches presentation.
ENGINE = {
    "core": set(),
    "data": {"core"},
    "input": {"core", "data"},
    "platform": {"core", "input"},
    "rhi": {"core", "platform"},
    "sim": {"core", "data"},
    "assets": {"core", "data"},
    "cook": {"core", "data", "assets"},
    "physics": {"core", "data", "sim"},
    "nav": {"core", "data", "sim", "physics"},
    "net": {"core", "data", "sim"},
    "render": {"core", "data", "assets", "rhi", "platform", "input"},
    "audio": {"core", "assets"},
    "ui": {"core", "data", "assets", "render", "platform"},
}

SIMULATION_SIDE = {"core", "data", "sim", "physics", "nav", "net", "assets"}

# Folder (relative to the repository) -> engine modules it may include.
OTHER = {
    "game/sim": SIMULATION_SIDE,
    "game/net": SIMULATION_SIDE,
    "game/input": {"core", "data", "sim", "input"},
    "game/config": {"core", "data"},
    "game/flow": {"core", "data", "sim", "input"},
    "game/present": set(ENGINE) - {"cook"},  # the game reads what is already cooked
    "editor": set(ENGINE) - {"cook"},
    "apps": set(ENGINE),
    "tests": set(ENGINE),
}

# Folder -> game folders it may include. The engine never includes the game, and game rules never include
# presentation.
GAME = {
    "game/sim": {"game/sim"},
    "game/net": {"game/sim", "game/net"},
    "game/input": {"game/sim", "game/input"},
    "game/config": {"game/config"},
    "game/flow": {"game/sim", "game/input", "game/config", "game/flow"},
    "game/present": {"game/sim", "game/config", "game/present"},
    "editor": {"game/sim", "game/config", "game/present"},
    "apps": {"game/sim", "game/net", "game/input", "game/config", "game/flow", "game/present"},
    "tests": {"game/sim", "game/net", "game/input", "game/config", "game/flow", "game/present"},
}

# Folders that may include editor/: the game never does.
EDITOR = {"editor", "apps", "tests"}

# Third-party include prefix -> folders allowed to include it directly.
THIRD_PARTY = {
    "Jolt/": {"engine/physics"},
    "Recast": {"engine/nav"},
    "enet/": {"engine/net"},
    "Detour": {"engine/nav"},
    "vulkan/": {"engine/rhi", "engine/render"},
    "volk.h": {"engine/rhi"},
    "vk_mem_alloc.h": {"engine/rhi"},
    "stb_": {"engine/assets"},
    "basisu/": {"engine/cook"},
    "fastgltf/": {"engine/cook"},
    "meshoptimizer": {"engine/cook"},
    "miniaudio.h": {"engine/audio", "engine/cook"},
    "RmlUi/": {"engine/ui"},
    "imgui": {"engine/render", "game/present", "editor", "tests"},
    "ImGuizmo": {"editor"},
    "SDL3/": {"engine/platform", "apps"},
    "spdlog/": {"engine/core"},
    "fmt/": set(),  # use std::format
    "TaskScheduler.h": {"engine/core"},
    "tracy/": {"engine/core"},
    "xxhash.h": {"engine/core"},
    "glm/": {"engine/core"},
    "nlohmann/": set(),  # engine/data/json.h is the JSON library
    "entt/": {"engine/sim", "engine/physics", "engine/net", "game", "editor", "tests"},
    "doctest/": {"tests"},
}

# Calls that break determinism or the logging rules (engine and game only).
BANNED = {
    r"\bstd::rand\b|(?<![\w:])rand\s*\(": "use the World's RNG; rand() differs between platforms",
    r"std::random_device|std::mt19937|std::\w+_distribution": "use the World's RNG; std distributions differ "
                                                               "between standard libraries",
    r"\bprintf\s*\(|std::cout|std::cerr": "use nr::log",
    r"#\s*pragma\s+once\b.*\n(?:.*\n)*?\s*using\s+namespace\s": "no using namespace in headers",
}

BANNED_EXEMPT = {"engine/core/log.cpp", "engine/core/assert.cpp"}
