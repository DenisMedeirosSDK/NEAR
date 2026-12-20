#include "core/profile.h"

#include "core/log.h"

#include <mutex>

namespace nr::profiler {
namespace {

std::mutex g_lifetime;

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

} // namespace nr::profiler
