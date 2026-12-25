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

void Host::read(Peer peer, std::span<const std::byte> bytes, const World& world, uint32_t open) {
    const bool stranger = std::ranges::find(strangers_, peer, &Stranger::peer) != strangers_.end();
    if (!stranger && std::ranges::find(guests_, peer, &Guest::peer) == guests_.end()) {
        return; // refused a moment ago, with more messages behind the first
    }
    data::BinaryReader in(bytes);
    if (in.pod<MessageType>() == MessageType::Hello && stranger) {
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

void Host::welcome(Peer peer, uint8_t players, const World& world, uint32_t open) {
    uint32_t free = open & ~taken();
    if (std::popcount(free) < players) {
        refuse(peer, Ending::Full);
        return;
    }
    Guest guest{.peer = peer, .slots = 0};
    for (uint8_t i = 0; i < players; ++i) {
        const uint32_t lowest = free & (~free + 1);
        guest.slots |= lowest;
        free &= ~lowest;
    }
    transport_->send(peer, Delivery::Reliable,
                     write_message(MessageType::Welcome, Welcome{.slots = guest.slots}).bytes);
    forget(peer); // as a stranger
    guests_.push_back(guest);
    send_state(peer, world);
    log::info("net", "guest {} joined with {} player(s), slots {:#x}", peer, players, guest.slots);
}

void Host::refuse(Peer peer, Ending why) {
    log::info("net", "guest {} refused: {}", peer, data::write(why).text);
    transport_->send(peer, Delivery::Reliable, write_message(MessageType::Refusal, Refusal{why}).bytes);
    transport_->disconnect(peer);
    forget(peer);
}

void Host::forget(Peer peer) {
    std::erase_if(guests_, [&](const Guest& guest) { return guest.peer == peer; });
    std::erase_if(strangers_, [&](const Stranger& stranger) { return stranger.peer == peer; });
}

void Host::send_state(const World& world) {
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
