#include "net/host.h"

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
    , desc_(desc) {}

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
    transport_->send(peer, Delivery::Reliable,
                     write_message(MessageType::Welcome, Welcome{.slots = guest.slots}).bytes);
    log::info("net", "guest {} joined with {} player(s), slots {:#x}", peer, players, guest.slots);
    forget(peer); // as a stranger
    guests_.push_back(std::move(guest));
    send_state(peer, world);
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
    for (const Guest& guest : guests_) {
        send_state(guest.peer, world);
    }
}

void Host::send_state(Peer peer, const World& world) {
    world.save(scratch_);
    data::BinaryWriter out;
    out.pod(MessageType::State);
    out.raw(scratch_.bytes.data(), scratch_.bytes.size());
    transport_->send(peer, Delivery::Reliable, out.bytes);
}

} // namespace nr::net
