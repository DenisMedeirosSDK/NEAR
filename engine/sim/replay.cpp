#include "sim/replay.h"

#include "data/json.h"
#include "data/serialize.h"

#include <algorithm>
#include <charconv>
#include <format>

namespace nr {

namespace {

constexpr std::string_view kFormat = "near-replay";
constexpr int64_t kVersion = 1;

std::string hex(uint64_t value) {
    return std::format("{:016x}", value);
}

Result<uint64_t> read_hex(const json::Value& value, const data::ReadContext& context) {
    uint64_t number = 0;
    if (value.is(json::Type::String)) {
        const char* first = value.text.data();
        const char* last = first + value.text.size();
        const auto [end, ec] = std::from_chars(first, last, number, 16);
        if (ec == std::errc{} && end == last && !value.text.empty()) {
            return number;
        }
    }
    return data::expected(context, value, "a hash as a hex string");
}

const json::Value* need(const json::Value& object, std::string_view key) {
    return object.is(json::Type::Object) ? object.find(key) : nullptr;
}

} // namespace

std::string write_replay(const Replay& replay) {
    json::Value header = json::Value::object();
    header.add("format", json::Value::from_string(std::string(kFormat)));
    header.add("version", json::Value::from_int(kVersion));
    header.add("scene", json::Value::from_string(replay.scene));
    header.add("scene_hash", json::Value::from_string(hex(replay.scene_hash)));
    header.add("seed", json::Value::from_int(static_cast<int64_t>(replay.seed)));
    if (!replay.state.empty()) {
        header.add("state", json::Value::from_string(replay.state));
    }
    std::string text = json::write(header, json::Style::Compact) + "\n";

    for (const ReplayTick& tick : replay.ticks) {
        json::Value line = json::Value::object();
        line.add("tick", json::Value::from_int(static_cast<int64_t>(tick.tick)));
        json::Value commands = json::Value::array();
        for (const SlotCommand& slot : tick.commands) {
            // [slot, move_x, move_y, yaw, pitch, buttons]: compact, since there is one per player per tick.
            json::Value item = json::Value::array();
            item.push(json::Value::from_int(slot.slot));
            item.push(json::Value::from_int(slot.command.move_x));
            item.push(json::Value::from_int(slot.command.move_y));
            item.push(json::Value::from_int(slot.command.yaw));
            item.push(json::Value::from_int(slot.command.pitch));
            item.push(json::Value::from_int(slot.command.buttons));
            commands.push(std::move(item));
        }
        line.add("commands", std::move(commands));
        if (tick.hash) {
            line.add("hash", json::Value::from_string(hex(*tick.hash)));
            json::Value sections = json::Value::object();
            for (const SectionHash& section : tick.sections) {
                sections.add(section.name, json::Value::from_string(hex(section.hash)));
            }
            line.add("sections", std::move(sections));
        }
        text += json::write(line, json::Style::Compact) + "\n";
    }
    return text;
}

Result<Replay> read_replay(std::string_view text, std::string_view source) {
    Replay replay;
    uint32_t line_number = 0;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        end = end == std::string_view::npos ? text.size() : end;
        const std::string_view line = text.substr(start, end - start);
        start = end + 1;
        ++line_number;
        if (line.find_first_not_of(" \r\t") == std::string_view::npos) {
            continue;
        }
        const std::string where = std::format("{}:{}", source, line_number);
        const data::ReadContext context{source};
        Result<json::Value> parsed = json::parse(line, source, line_number);
        if (!parsed) {
            return std::unexpected(std::move(parsed).error());
        }
        const json::Value& value = *parsed;
        if (line_number == 1) {
            const json::Value* format = need(value, "format");
            const json::Value* version = need(value, "version");
            if (format == nullptr || format->text != kFormat || version == nullptr ||
                version->whole != kVersion) {
                return fail("{}: not a replay of version {} (first line needs \"format\": \"{}\")", where,
                            kVersion, kFormat);
            }
            const json::Value* scene = need(value, "scene");
            const json::Value* scene_hash = need(value, "scene_hash");
            const json::Value* seed = need(value, "seed");
            if (scene == nullptr || scene_hash == nullptr || seed == nullptr) {
                return fail("{}: header needs scene, scene_hash and seed", where);
            }
            if (Result<void> read = data::read(*scene, replay.scene, context); !read) {
                return std::unexpected(std::move(read).error());
            }
            if (Result<void> read = data::read(*seed, replay.seed, context); !read) {
                return std::unexpected(std::move(read).error());
            }
            Result<uint64_t> hash = read_hex(*scene_hash, context);
            if (!hash) {
                return std::unexpected(std::move(hash).error());
            }
            replay.scene_hash = *hash;
            if (const json::Value* state = need(value, "state")) {
                if (Result<void> read = data::read(*state, replay.state, context); !read) {
                    return std::unexpected(std::move(read).error());
                }
            }
            continue;
        }

        ReplayTick tick;
        const json::Value* number = need(value, "tick");
        const json::Value* commands = need(value, "commands");
        const json::Value* hash = need(value, "hash");
        const json::Value* sections = need(value, "sections");
        if (number == nullptr || commands == nullptr || !commands->is(json::Type::Array) ||
            (hash == nullptr) != (sections == nullptr) ||
            (sections != nullptr && !sections->is(json::Type::Object))) {
            return fail("{}: a tick line needs tick and commands, and may have hash with sections", where);
        }
        if (Result<void> read = data::read(*number, tick.tick, context); !read) {
            return std::unexpected(std::move(read).error());
        }
        const uint64_t expected_tick = replay.ticks.empty() ? 1 : replay.ticks.back().tick + 1;
        const bool any = replay.ticks.empty() && !replay.state.empty();
        if (tick.tick != expected_tick && !any) {
            return fail("{}: tick {} where {} was expected; lines must be consecutive", where, tick.tick,
                        expected_tick);
        }
        for (const json::Value& item : commands->items) {
            if (!item.is(json::Type::Array) || item.items.size() != 6) {
                return data::expected(context, item, "[slot, move_x, move_y, yaw, pitch, buttons]");
            }
            SlotCommand slot;
            Result<void> read = data::read(item.items[0], slot.slot, context);
            read = read ? data::read(item.items[1], slot.command.move_x, context) : read;
            read = read ? data::read(item.items[2], slot.command.move_y, context) : read;
            read = read ? data::read(item.items[3], slot.command.yaw, context) : read;
            read = read ? data::read(item.items[4], slot.command.pitch, context) : read;
            read = read ? data::read(item.items[5], slot.command.buttons, context) : read;
            if (!read) {
                return std::unexpected(std::move(read).error());
            }
            if (slot.slot >= kMaxPlayers) {
                return data::error_at(context, item.at,
                                      std::format("slot {} is out of 0..{}", slot.slot, kMaxPlayers - 1));
            }
            tick.commands.push_back(slot);
        }
        if (hash != nullptr) {
            Result<uint64_t> total = read_hex(*hash, context);
            if (!total) {
                return std::unexpected(std::move(total).error());
            }
            tick.hash = *total;
            for (const json::Member& member : sections->members) {
                Result<uint64_t> section = read_hex(member.value, context);
                if (!section) {
                    return std::unexpected(std::move(section).error());
                }
                tick.sections.push_back({member.key, *section});
            }
        }
        replay.ticks.push_back(std::move(tick));
    }
    if (line_number == 0) {
        return fail("{}: empty replay", source);
    }
    return replay;
}

ReplayTick capture_tick(const World& world, std::span<const SlotCommand> commands, Snapshot& scratch) {
    world.save(scratch);
    ReplayTick tick;
    tick.tick = world.tick;
    tick.commands.assign(commands.begin(), commands.end());
    tick.hash = hash_snapshot(scratch);
    for (const SnapshotSection& section : scratch.sections) {
        tick.sections.push_back({section.name, hash_section(scratch, section)});
    }
    return tick;
}

std::string Divergence::describe() const {
    std::string names;
    for (const std::string& name : sections) {
        names += names.empty() ? name : ", " + name;
    }
    return std::format("diverged at tick {}; sections that differ: {}", tick,
                       names.empty() ? "unknown" : names);
}

std::optional<Divergence> compare(const ReplayTick& expected, const ReplayTick& actual) {
    if (!expected.hash || expected.hash == actual.hash) {
        return std::nullopt;
    }
    Divergence divergence{actual.tick, {}};
    for (const SectionHash& section : actual.sections) {
        const auto recorded = std::ranges::find(expected.sections, section.name, &SectionHash::name);
        if (recorded == expected.sections.end() || recorded->hash != section.hash) {
            divergence.sections.push_back(section.name);
        }
    }
    return divergence;
}

std::optional<Divergence> play_replay(World& world, TickFunction tick, const Replay& replay,
                                      uint64_t max_ticks, bool verify) {
    Snapshot scratch;
    for (const ReplayTick& recorded : replay.ticks) {
        if (recorded.tick > max_ticks) {
            break;
        }
        tick(world, recorded.commands);
        if (verify && recorded.hash) {
            if (auto divergence = compare(recorded, capture_tick(world, recorded.commands, scratch))) {
                return divergence;
            }
        }
    }
    return std::nullopt;
}

} // namespace nr
