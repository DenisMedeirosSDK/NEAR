#include "core/profile.h"

#include "core/log.h"

#include <cstring>
#include <mutex>

#if NR_PROFILE
#include <tracy/TracyC.h>
#endif

namespace nr::profiler {
namespace {

std::mutex g_lifetime;

#if NR_PROFILE
constexpr uint8_t kGpuContext = 0;
constexpr uint8_t kVulkanContext = 2; // tracy::GpuContextType::Vulkan
bool g_gpu_context = false;
uint16_t g_gpu_query = 0;
#endif

} // namespace

void start() {
#if NR_PROFILE
    const std::scoped_lock lock(g_lifetime);
    if (!g_active) {
        tracy::StartupProfiler();
        g_active = true;
        log::info("profiler", "Tracy listening on localhost");
    }
#else
    log::warn("profiler", "this build has no profiler; use the dev preset");
#endif
}

void stop() {
#if NR_PROFILE
    const std::scoped_lock lock(g_lifetime);
    if (g_active) {
        g_active = false;
        g_gpu_context = false;
        tracy::ShutdownProfiler();
    }
#endif
}

void set_thread_name(const char* name) {
#if NR_PROFILE
    // Tracy is built with manual lifetime: touching it before start() crashes. Threads created before start()
    // stay unnamed, so apps start the profiler before creating the JobSystem.
    if (active()) {
        tracy::SetThreadName(name);
    }
#else
    (void)name;
#endif
}

void gpu_marks(std::span<const GpuMark> marks, float nanoseconds_per_tick) {
#if NR_PROFILE
    if (!active() || marks.empty()) {
        return;
    }
    if (!g_gpu_context) {
        g_gpu_context = true;
        ___tracy_emit_gpu_new_context_serial({.gpuTime = static_cast<int64_t>(marks.front().ticks),
                                              .period = nanoseconds_per_tick,
                                              .context = kGpuContext,
                                              .flags = 0,
                                              .type = kVulkanContext});
        constexpr std::string_view kName = "GPU";
        ___tracy_emit_gpu_context_name_serial(
            {.context = kGpuContext, .name = kName.data(), .len = static_cast<uint16_t>(kName.size())});
    }
    // Everything or nothing: a client that connects halfway must not see the end of a zone it did not see
    // begin.
    if (!TracyIsConnected) {
        return;
    }
    for (const GpuMark& mark : marks) {
        const uint16_t query = g_gpu_query++;
        if (mark.name != nullptr) {
            constexpr std::string_view kSource = "gpu";
            const uint64_t location =
                ___tracy_alloc_srcloc_name(0, kSource.data(), kSource.size(), kSource.data(), kSource.size(),
                                           mark.name, std::strlen(mark.name), 0);
            ___tracy_emit_gpu_zone_begin_alloc_serial(
                {.srcloc = location, .queryId = query, .context = kGpuContext});
        } else {
            ___tracy_emit_gpu_zone_end_serial({.queryId = query, .context = kGpuContext});
        }
        ___tracy_emit_gpu_time_serial(
            {.gpuTime = static_cast<int64_t>(mark.ticks), .queryId = query, .context = kGpuContext});
    }
#else
    (void)marks;
    (void)nanoseconds_per_tick;
#endif
}

} // namespace nr::profiler
