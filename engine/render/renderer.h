#pragma once

// Draws frames to a window. Vulkan stays inside the module: callers only see this class.

#include "core/error.h"
#include "platform/platform.h"

#include <memory>

namespace nr::render {

class Renderer {
public:
    // The window must have been created with WindowDesc::vulkan, and outlive the renderer.
    static Result<Renderer> create(const platform::Platform& platform, const platform::Window& window);

    Renderer(Renderer&&) noexcept;
    Renderer& operator=(Renderer&&) noexcept;
    ~Renderer();

    // The window's size in pixels changed.
    void resize(platform::Extent size);

    // False when there was nothing to draw to, such as in a minimized window.
    bool draw();

private:
    struct Impl;

    explicit Renderer(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;
};

} // namespace nr::render
