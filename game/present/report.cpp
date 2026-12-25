#include "game/present/report.h"

#include "core/file.h"
#include "core/log.h"
#include "sim/scene.h"

#include <chrono>
#include <ctime>
#include <format>
#include <system_error>
#include <utility>

namespace game {

namespace {

std::string local_time() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm parts{};
#ifdef _WIN32
    localtime_s(&parts, &now);
#else
    localtime_r(&now, &parts);
#endif
    return std::format("{:04}-{:02}-{:02}_{:02}-{:02}-{:02}", parts.tm_year + 1900, parts.tm_mon + 1,
                       parts.tm_mday, parts.tm_hour, parts.tm_min, parts.tm_sec);
}

} // namespace

nr::Result<std::filesystem::path> write_report(const std::filesystem::path& reports, const Report& report) {
    const std::string time = local_time();
    std::error_code error;
    std::filesystem::create_directories(reports, error);
    std::filesystem::path folder = reports / time;
    for (int i = 2; !std::filesystem::create_directory(folder, error); ++i) {
        if (error || i > 100) {
            return nr::fail("cannot create {}: {}", nr::path_to_utf8(folder), error.message());
        }
        folder = reports / std::format("{}_{}", time, i); // two in the same second
    }

    nr::json::Value info = nr::json::Value::object();
    info.add("version", nr::json::Value::from_int(1));
    info.add("time", nr::json::Value::from_string(time));
    info.add("reason", nr::json::Value::from_string(report.crash.empty() ? "asked" : "crash"));
    uint64_t tick = report.world != nullptr ? report.world->tick : 0;
    if (report.replay != nullptr) {
        info.add("scene", nr::json::Value::from_string(report.replay->scene));
        tick = report.replay->ticks.empty() ? 0 : report.replay->ticks.back().tick;
    }
    info.add("tick", nr::json::Value::from_int(static_cast<int64_t>(tick)));
    for (const nr::json::Member& member : report.info.members) {
        info.add(member.key, member.value);
    }
    std::string log;
    for (const std::string& line : nr::log::recent()) {
        log += line + "\n";
    }

    // The most useful first: a crash may have left little that still works.
    nr::Result<void> written;
    if (report.replay != nullptr) {
        written = nr::write_text_atomic(folder / "input.replay", nr::write_replay(*report.replay));
    }
    const auto then = [&](auto&& write) {
        if (written) {
            written = write();
        }
    };
    if (report.replay != nullptr && !report.replay->state.empty()) {
        then([&] { return nr::write_atomic(folder / report.replay->state, report.start_state); });
    }
    if (!report.crash.empty()) {
        then([&] { return nr::write_text_atomic(folder / "crash.txt", report.crash + "\n"); });
    }
    then([&] { return nr::write_text_atomic(folder / "info.json", nr::json::write(info)); });
    then([&] { return nr::write_text_atomic(folder / "log.jsonl", log); });
    if (report.world != nullptr) {
        then([&] { return nr::save_state(*report.world, folder / "now.state"); });
        then([&] {
            return nr::write_text_atomic(folder / "state.json",
                                         nr::json::write(nr::dump_world(*report.world)));
        });
    }
    if (report.picture != nullptr) {
        then([&] { return nr::assets::write_png(folder / "screenshot.png", *report.picture); });
    }
    if (!written) {
        return std::unexpected(std::move(written).error());
    }
    return folder;
}

} // namespace game
