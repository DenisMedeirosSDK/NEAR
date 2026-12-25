#include "net/client.h"

#include "core/assert.h"
#include "core/log.h"
#include "net/protocol.h"

#include <bit>
#include <utility>

namespace nr::net {

Client::Client(std::unique_ptr<ITransport> transport, const Desc& desc)
    : transport_(std::move(transport))
    , desc_(desc) {}

void Client::update(double seconds, World& world) {
    incoming_.clear();
    transport_->update(seconds, incoming_);
    for (const Incoming& incoming : incoming_) {
        if (ending_ != Ending::None) {
            return;
        }
        switch (incoming.kind) {
        case Incoming::Kind::Connected:
            host_ = incoming.peer;
            transport_->send(host_, Delivery::Reliable,
                             write_message(MessageType::Hello, Hello{.layout = world.layout_hash(),
                                                                     .data = desc_.data,
                                                                     .players = desc_.players})
                                 .bytes);
            break;
        case Incoming::Kind::Message:
            read(incoming.bytes, world);
            break;
        case Incoming::Kind::Disconnected:
            end(host_ == 0 ? Ending::Unreachable : Ending::Lost);
            break;
        }
    }
}

void Client::send(std::span<const PlayerCommand> commands) {
    NR_ASSERT(joined_, "only who is in the game plays");
    NR_ASSERT(commands.size() == static_cast<size_t>(std::popcount(slots_)),
              "{} commands for slots {:#x}, which need one each", commands.size(), slots_);
    sent_.emplace_back(commands.begin(), commands.end());
    ++newest_;
    while (sent_.size() > kMostRepeated) {
        sent_.pop_front();
    }
    data::BinaryWriter out = write_message(
        MessageType::Commands, Commands{.newest = newest_, .ticks = static_cast<uint8_t>(sent_.size())});
    for (const std::vector<PlayerCommand>& tick : sent_) {
        for (const PlayerCommand& command : tick) {
            data::save(out, command);
        }
    }
    transport_->send(host_, Delivery::Unreliable, out.bytes);
}

void Client::read(std::span<const std::byte> bytes, World& world) {
    data::BinaryReader in(bytes);
    switch (in.pod<MessageType>()) {
    case MessageType::Welcome: {
        Welcome welcome;
        data::load(in, welcome);
        slots_ = welcome.slots;
        break;
    }
    case MessageType::Refusal: {
        Refusal refusal;
        data::load(in, refusal);
        end(refusal.why == Ending::None || refusal.why > Ending::Lost ? Ending::Misunderstood : refusal.why);
        return;
    }
    case MessageType::State: {
        const Result<void> restored = world.restore(bytes.subspan(in.position()));
        if (!restored) {
            log::error("net", "the state the host sent cannot be used: {}", restored.error().to_string());
            end(Ending::Misunderstood);
            return;
        }
        joined_ = true;
        log::info("net", "joined at tick {}", world.tick);
        return;
    }
    default:
        in.fail();
        break;
    }
    if (in.failed()) {
        log::error("net", "the host sent {} bytes that make no sense", bytes.size());
        end(Ending::Misunderstood);
    }
}

void Client::end(Ending why) {
    ending_ = why;
    joined_ = false;
    transport_->disconnect(host_);
}

} // namespace nr::net
