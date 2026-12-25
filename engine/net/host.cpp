#include "net/host.h"

#include "core/assert.h"
#include "core/log.h"
#include "net/protocol.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace nr::net {

namespace {

constexpr double kSecondsToGreet = 5.0;

} // namespace

Host::Host(std::unique_ptr<ITransport> transport, const Desc& desc)
    : transport_(std::move(transport))
    , desc_(desc)
    , kept_(kSnapshotsKept) {}

void Host::update(double seconds, const World& world, uint32_t open) {
    incoming_.clear();
    transport_->update(seconds, incoming_);
    for (const Incoming& incoming : incoming_) {
        switch (incoming.kind) {
        case Incoming::Kind::Connected:
            strangers_.push_back({incoming.peer, seconds});
            break;
        case Incoming::Kind::Message:
            read(incoming.peer, incoming.bytes, world, open);
            break;
        case Incoming::Kind::Disconnected:
            log::info("net", "guest {} left", incoming.peer);
            forget(incoming.peer);
            break;
        }
    }
    // Somebody on this machine took the place.
    std::erase_if(gone_, [&](const SlotCommand& player) { return ((open >> player.slot) & 1u) == 0; });
    for (size_t i = 0; i < strangers_.size();) {
        if (seconds - strangers_[i].since > kSecondsToGreet) {
            refuse(strangers_[i].peer, Ending::Misunderstood); // and takes it from the list
        } else {
            ++i;
        }
    }
}

uint32_t Host::taken() const {
    uint32_t slots = 0;
    for (const Guest& guest : guests_) {
        slots |= guest.slots;
    }
    return slots;
}

uint32_t Host::vacant() const {
    uint32_t slots = 0;
    for (const SlotCommand& player : gone_) {
        slots |= 1u << player.slot;
    }
    return slots;
}

void Host::commands(std::vector<SlotCommand>& out) {
    for (Guest& guest : guests_) {
        uint32_t left = guest.slots;
        for (const PlayerCommand& command : guest.commands.next()) {
            out.push_back({static_cast<uint8_t>(std::countr_zero(left)), command});
            left &= left - 1;
        }
    }
    out.insert(out.end(), gone_.begin(), gone_.end());
    std::ranges::sort(out, {}, &SlotCommand::slot);
}

void Host::read(Peer peer, std::span<const std::byte> bytes, const World& world, uint32_t open) {
    const bool stranger = std::ranges::find(strangers_, peer, &Stranger::peer) != strangers_.end();
    const auto guest = std::ranges::find(guests_, peer, &Guest::peer);
    if (!stranger && guest == guests_.end()) {
        return; // refused a moment ago, with more messages behind the first
    }
    data::BinaryReader in(bytes);
    const auto type = in.pod<MessageType>();
    if (type == MessageType::Commands && !stranger) {
        hear_commands(*guest, in);
        if (!in.failed() && in.remaining() == 0) {
            return;
        }
    }
    if (type == MessageType::Hello && stranger) {
        Hello hello;
        data::load(in, hello);
        // Whoever speaks another protocol may have more or fewer fields after the first ones.
        if (hello.greeting == kGreeting &&
            (hello.protocol != kProtocol || hello.layout != world.layout_hash())) {
            refuse(peer, Ending::OtherVersion);
            return;
        }
        if (hello.greeting == kGreeting && !in.failed() && in.remaining() == 0 && hello.players > 0) {
            if (hello.data != desc_.data) {
                refuse(peer, Ending::OtherData);
            } else {
                welcome(peer, hello.players, world, open);
            }
            return;
        }
    }
    log::warn("net", "guest {} sent {} bytes that make no sense", peer, bytes.size());
    refuse(peer, Ending::Misunderstood);
}

void Host::hear_commands(Guest& guest, data::BinaryReader& in) {
    Commands header;
    data::load(in, header);
    if (header.ticks == 0 || header.ticks > kMostRepeated || header.ticks > header.newest) {
        in.fail();
        return;
    }
    if (header.seen > match_began_ && header.seen <= number_) { // of another match otherwise
        guest.seen = std::max(guest.seen, header.seen);
    }
    const auto players = static_cast<size_t>(std::popcount(guest.slots));
    for (uint32_t tick = header.newest - header.ticks + 1; tick <= header.newest && !in.failed(); ++tick) {
        std::vector<PlayerCommand> commands(players);
        for (PlayerCommand& command : commands) {
            data::load(in, command);
            // As nr::quantize() makes them.
            command.move_x = std::max<int8_t>(command.move_x, -127);
            command.move_y = std::max<int8_t>(command.move_y, -127);
            command.buttons &= desc_.buttons;
        }
        if (!in.failed()) {
            guest.commands.push(tick, commands);
        }
        if (tick == UINT32_MAX) {
            break;
        }
    }
}

void Host::welcome(Peer peer, uint8_t players, const World& world, uint32_t open) {
    uint32_t free = open & ~taken();
    if (std::popcount(free) < players) {
        refuse(peer, Ending::Full);
        return;
    }
    Guest guest{.peer = peer, .slots = 0, .commands = CommandQueue(players)};
    for (uint8_t i = 0; i < players; ++i) {
        const uint32_t from = (free & vacant()) != 0 ? free & vacant() : free;
        const uint32_t lowest = from & (~from + 1);
        guest.slots |= lowest;
        free &= ~lowest;
    }
    std::erase_if(gone_, [&](const SlotCommand& player) { return ((guest.slots >> player.slot) & 1u) != 0; });
    log::info("net", "guest {} joined with {} player(s), slots {:#x}", peer, players, guest.slots);
    forget(peer); // as a stranger
    guests_.push_back(std::move(guest));
    send(guests_.back(), Delivery::Reliable,
         write_message(MessageType::Welcome, Welcome{.slots = guests_.back().slots}).bytes);
    send_state(guests_.back(), world);
}

void Host::refuse(Peer peer, Ending why) {
    log::info("net", "guest {} refused: {}", peer, data::write(why).text);
    transport_->send(peer, Delivery::Reliable, write_message(MessageType::Refusal, Refusal{why}).bytes);
    transport_->disconnect(peer);
    forget(peer);
}

void Host::forget(Peer peer) {
    if (const auto guest = std::ranges::find(guests_, peer, &Guest::peer); guest != guests_.end()) {
        uint32_t left = guest->slots;
        for (const PlayerCommand& last : guest->commands.last()) {
            gone_.push_back({static_cast<uint8_t>(std::countr_zero(left)), at_rest(last)});
            left &= left - 1;
        }
    }
    std::erase_if(guests_, [&](const Guest& guest) { return guest.peer == peer; });
    std::erase_if(strangers_, [&](const Stranger& stranger) { return stranger.peer == peer; });
}

void Host::send_state(const World& world) {
    gone_.clear();
    happened_.clear();
    ++match_;
    match_began_ = number_;
    for (Guest& guest : guests_) {
        guest.seen = 0;
        send_state(guest, world);
    }
}

void Host::send_state(Guest& guest, const World& world) {
    guest.since = world.tick;
    world.save(scratch_);
    data::BinaryWriter out =
        write_message(MessageType::State, StateHeader{.match = match_, .taken = guest.commands.taken()});
    out.raw(scratch_.bytes.data(), scratch_.bytes.size());
    send(guest, Delivery::Reliable, out.bytes);
}

void Host::after_tick(const World& world) {
    std::erase_if(happened_, [&](const Happened& before) { return before.tick + kTicksKept <= world.tick; });
    if (guests_.empty()) {
        return;
    }
    data::BinaryWriter events;
    write_events(world, events);
    if (!events.bytes.empty()) {
        happened_.push_back({.tick = world.tick, .bytes = std::move(events.bytes)});
    }
    if (world.tick % kTicksPerSnapshot != 0) {
        return;
    }
    ++number_;
    WorldState& now = kept_[number_ % kept_.size()];
    capture(world, now);
    for (Guest& guest : guests_) {
        send_snapshot(guest, now);
    }
}

void Host::send_snapshot(Guest& guest, const WorldState& now) {
    const WorldState nothing;
    const bool kept = guest.seen != 0 && number_ - guest.seen < kept_.size();
    const WorldState& from = kept ? kept_[guest.seen % kept_.size()] : nothing;
    const uint64_t known = kept ? from.tick : guest.since;
    const auto first =
        std::ranges::find_if(happened_, [&](const Happened& what) { return what.tick > known; });
    data::BinaryWriter whole;
    data::save(whole, SnapshotHeader{.from = kept ? guest.seen : 0,
                                     .tick = now.tick,
                                     .active = now.active,
                                     .taken = guest.commands.taken(),
                                     .happened = static_cast<uint8_t>(happened_.end() - first)});
    for (const Happened& what : std::ranges::subrange(first, happened_.end())) {
        NR_ASSERT(what.bytes.size() <= UINT16_MAX, "the events of tick {} have {} bytes", what.tick,
                  what.bytes.size());
        data::save(whole, EventsHeader{.before = static_cast<uint8_t>(now.tick - what.tick),
                                       .size = static_cast<uint16_t>(what.bytes.size())});
        whole.raw(what.bytes.data(), what.bytes.size());
    }
    write_difference(from, now, whole);
    const size_t pieces = (whole.bytes.size() + kPieceBytes - 1) / kPieceBytes;
    if (pieces > UINT8_MAX) {
        log::error("net", "{} bytes changed in the World, too many for a snapshot", whole.bytes.size());
        return;
    }
    for (size_t i = 0; i < pieces; ++i) {
        const size_t begin = i * kPieceBytes;
        const size_t size = std::min(kPieceBytes, whole.bytes.size() - begin);
        data::BinaryWriter out =
            write_message(MessageType::Snapshot, PieceHeader{.match = match_,
                                                             .number = number_,
                                                             .piece = static_cast<uint8_t>(i),
                                                             .pieces = static_cast<uint8_t>(pieces)});
        out.raw(whole.bytes.data() + begin, size);
        send(guest, Delivery::Unreliable, out.bytes);
    }
}

void Host::send(Guest& guest, Delivery delivery, std::span<const std::byte> bytes) {
    guest.sent_bytes += bytes.size();
    transport_->send(guest.peer, delivery, bytes);
}

} // namespace nr::net
