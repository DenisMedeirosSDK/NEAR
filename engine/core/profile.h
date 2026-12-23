#pragma once

// Tracy zones. Off until profiler::start() is called (the apps do it for --profile), and then visible only to
// a Tracy GUI or tracy-capture on the same machine. Compiled out of ship.
//
//   void update_doors(World& w) {
//       NR_ZONE("update_doors");
//       ...

#include <atomic>
#include <cstdint>
#include <span>

namespace nr::profiler {

inline std::atomic<bool> g_active = false;

void start();
// Can take about 10 s while Tracy closes its listening socket. Call once, when the app exits.
void stop();

inline bool active() {
    return g_active.load(std::memory_order_relaxed);
}

// Does nothing before start().
void set_thread_name(const char* name);

// A timestamp of the GPU: the start of a zone, or the end of the last one still open when `name` is null.
struct GpuMark {
    const char* name = nullptr;
    uint64_t ticks = 0;
};

// The zones of a frame the GPU finished, nested as they were recorded. They show up in Tracy when the CPU
// learns of them, a frame or two late; the durations are the GPU's. Always from the same thread.
void gpu_marks(std::span<const GpuMark> marks, float nanoseconds_per_tick);

} // namespace nr::profiler

#if NR_PROFILE
#include <tracy/Tracy.hpp>
#define NR_ZONE(name) ZoneNamedN(NR_CONCAT(nr_zone_, __LINE__), name, ::nr::profiler::active())
#define NR_FRAME_MARK()                                                                                      \
    do {                                                                                                     \
        if (::nr::profiler::active()) {                                                                      \
            FrameMark;                                                                                       \
        }                                                                                                    \
    } while (false)
#define NR_CONCAT(a, b) NR_CONCAT_IMPL(a, b)
#define NR_CONCAT_IMPL(a, b) a##b
#else
#define NR_ZONE(name) static_cast<void>(0)
#define NR_FRAME_MARK() static_cast<void>(0)
#endif
