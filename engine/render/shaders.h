#pragma once

// Every shader of the engine, as SPIR-V embedded in the executable by cmake/NearShaders.cmake. The source of
// `name` is engine/render/shaders/name.slang, and its entry points are vertex_main and
// fragment_main, or compute_main.

#include <cstdint>
#include <span>

namespace nr::render::shaders {

std::span<const uint32_t> lines();
std::span<const uint32_t> particles();
std::span<const uint32_t> scene();
std::span<const uint32_t> skin();
std::span<const uint32_t> tonemap();
std::span<const uint32_t> ui();

} // namespace nr::render::shaders
