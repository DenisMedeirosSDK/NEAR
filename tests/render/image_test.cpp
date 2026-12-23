// Whole pictures against references, one set per GPU (support/reference.h).

#include "render/renderer.h"
#include "support/gpu.h"
#include "support/reference.h"

#include <doctest/doctest.h>

#include <optional>
#include <ostream>

using namespace nr::render;

TEST_CASE("image: triangle") {
    std::optional<Renderer> renderer = gpu::renderer_or_skip();
    if (!renderer) {
        return;
    }
    const nr::Result<Picture> picture = renderer->capture({.width = 320, .height = 180});
    REQUIRE_MESSAGE(picture, (picture ? "" : picture.error().to_string()));
    check_reference("triangle", *picture, renderer->gpu());
}
