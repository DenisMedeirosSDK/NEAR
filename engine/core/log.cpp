#include "core/log.h"

#include <spdlog/async_logger.h>
#include <spdlog/details/thread_pool.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_sinks.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <string>

namespace nr::log {
namespace {

constexpr size_t kQueueSize = 8192;
constexpr size_t kRecent = 2000;

struct Backend {
    std::shared_ptr<spdlog::details::thread_pool> pool;
    std::shared_ptr<spdlog::logger> console;
    std::shared_ptr<spdlog::logger> jsonl;
};

const std::chrono::steady_clock::time_point kStart = std::chrono::steady_clock::now();
std::atomic<uint64_t> g_tick;
std::mutex g_recent_mutex;
std::deque<std::string> g_recent;

// shared_ptr so that a message being written keeps the backend alive during shutdown.
std::atomic<std::shared_ptr<Backend>> g_backend;
std::mutex g_lifetime;

std::string_view name_of(Level level) {
    switch (level) {
    case Level::Debug:
        return "debug";
    case Level::Info:
        return "info";
    case Level::Warn:
        return "warn";
    case Level::Error:
        return "error";
    }
    return "unknown";
}

spdlog::level::level_enum to_spdlog(Level level) {
    switch (level) {
    case Level::Debug:
        return spdlog::level::debug;
    case Level::Info:
        return spdlog::level::info;
    case Level::Warn:
        return spdlog::level::warn;
    case Level::Error:
        break;
    }
    return spdlog::level::err;
}

void append_json_string(std::string& out, std::string_view text) {
    out += '"';
    for (const char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                out += std::format("\\u{:04x}", static_cast<unsigned>(c));
            } else {
                out += c;
            }
        }
    }
    out += '"';
}

std::string to_json(double seconds, Level level, std::string_view module, std::string_view message) {
    std::string line = std::format("{{\"t\":{:.4f},\"tick\":{},\"level\":\"{}\",\"module\":", seconds,
                                   g_tick.load(std::memory_order_relaxed), name_of(level));
    append_json_string(line, module);
    line += ",\"msg\":";
    append_json_string(line, message);
    line += '}';
    return line;
}

std::shared_ptr<spdlog::logger> make_logger(const Backend& backend, spdlog::sink_ptr sink,
                                            spdlog::level::level_enum level) {
    // Blocks when the queue is full: losing the messages that precede a bug is worse than a slow frame.
    auto logger = std::make_shared<spdlog::async_logger>("nr", std::move(sink), backend.pool,
                                                         spdlog::async_overflow_policy::block);
    logger->set_pattern("%v");
    logger->set_level(level);
    logger->flush_on(spdlog::level::warn);
    return logger;
}

} // namespace

void init(const Options& options) {
    const std::scoped_lock lock(g_lifetime);
    auto backend = std::make_shared<Backend>();
    backend->pool = std::make_shared<spdlog::details::thread_pool>(kQueueSize, 1);
    backend->console = make_logger(*backend, std::make_shared<spdlog::sinks::stderr_sink_mt>(),
                                   to_spdlog(options.console_level));
    if (!options.jsonl_path.empty()) {
        // Throws when the file cannot be created: starting without the requested log would hide the problem.
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(options.jsonl_path.string(), true);
        backend->jsonl = make_logger(*backend, std::move(sink), spdlog::level::debug);
    }
    g_backend.store(std::move(backend));
}

void shutdown() {
    const std::scoped_lock lock(g_lifetime);
    // The last owner destroys the thread pool, which drains the queue before joining.
    g_backend.store(nullptr);
}

void write(Level level, std::string_view module, std::string_view message) {
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - kStart;
    const std::string json = to_json(elapsed.count(), level, module, message);
    {
        const std::scoped_lock lock(g_recent_mutex);
        if (g_recent.size() == kRecent) {
            g_recent.pop_front();
        }
        g_recent.push_back(json);
    }
    const std::shared_ptr<Backend> backend = g_backend.load();
    const std::string line = std::format("[{}] {}: {}", name_of(level), module, message);
    if (!backend) {
        std::fprintf(stderr, "%s\n", line.c_str());
        return;
    }
    backend->console->log(to_spdlog(level), spdlog::string_view_t(line));
    if (backend->jsonl) {
        backend->jsonl->log(to_spdlog(level), spdlog::string_view_t(json));
    }
}

void set_tick(uint64_t tick) {
    g_tick.store(tick, std::memory_order_relaxed);
}

std::vector<std::string> recent() {
    const std::scoped_lock lock(g_recent_mutex);
    return {g_recent.begin(), g_recent.end()};
}

} // namespace nr::log
