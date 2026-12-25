#include "net/client.h"

#include "core/assert.h"
#include "core/log.h"
#include "net/protocol.h"

#include <algorithm>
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
    data::BinaryWriter out =
        write_message(MessageType::Commands, Commands{.newest = newest_,
                                                      .ticks = static_cast<uint8_t>(sent_.size()),
                                                      .seen = seen_.empty() ? 0 : seen_.back().number});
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
        StateHeader header;
        data::load(in, header);
        begin_match(header.match, header.taken, bytes.subspan(in.position()), world);
        return;
    }
    case MessageType::Snapshot:
        read_piece(in);
        break;
    default:
        in.fail();
        break;
    }
    if (in.failed()) {
        log::error("net", "the host sent {} bytes that make no sense", bytes.size());
        end(Ending::Misunderstood);
    }
}

void Client::begin_match(uint32_t match, uint32_t taken, std::span<const std::byte> state, World& world) {
    if (const Result<void> restored = world.restore(state); !restored) {
        log::error("net", "the state the host sent cannot be used: {}", restored.error().to_string());
        end(Ending::Misunderstood);
        return;
    }
    match_ = match;
    waiting_.clear();
    seen_.clear();
    capture(world, first_);
    taken_ = taken;
    told_ = world.tick;
    playback_.begin(world);
    joined_ = true;
    log::info("net", "in the game from tick {}", world.tick);
}

void Client::read_piece(data::BinaryReader& in) {
    PieceHeader header;
    data::load(in, header);
    if (in.failed() || header.piece >= header.pieces) {
        in.fail();
        return;
    }
    std::vector<std::byte> bytes(in.remaining());
    in.raw(bytes.data(), bytes.size());
    // The state of a match may arrive after its first snapshots, and before the last ones of the other.
    if (!joined_ || header.match != match_ || (!seen_.empty() && header.number <= seen_.back().number)) {
        return;
    }
    auto found = std::ranges::lower_bound(waiting_, header.number, {}, &Pieces::number);
    if (found == waiting_.end() || found->number != header.number) {
        found = waiting_.insert(found, {.number = header.number, .missing = header.pieces, .pieces = {}});
        found->pieces.resize(header.pieces);
    }
    if (found->pieces.size() != header.pieces || bytes.empty()) {
        in.fail();
        return;
    }
    if (!found->pieces[header.piece].empty()) {
        return;
    }
    found->pieces[header.piece] = std::move(bytes);
    if (--found->missing > 0) {
        return;
    }
    std::vector<std::byte> whole;
    for (const std::vector<std::byte>& piece : found->pieces) {
        whole.insert(whole.end(), piece.begin(), piece.end());
    }
    waiting_.erase(waiting_.begin(), found + 1); // the older ones are of no use anymore
    read_snapshot(header.number, whole);
}

void Client::read_snapshot(uint32_t number, std::span<const std::byte> bytes) {
    data::BinaryReader in(bytes);
    SnapshotHeader header;
    data::load(in, header);
    const WorldState nothing;
    const WorldState* from = &nothing;
    if (header.from != 0) {
        const auto found = std::ranges::find(seen_, header.from, &Seen::number);
        if (found == seen_.end()) {
            log::warn("net", "snapshot {} is a difference from {}, which is not here anymore", number,
                      header.from);
            return;
        }
        from = &found->state;
    }
    for (uint8_t i = 0; i < header.happened && !in.failed(); ++i) {
        EventsHeader events;
        data::load(in, events);
        const uint64_t tick = header.tick - events.before;
        if (events.size > in.remaining() || events.before > header.tick) {
            in.fail();
        } else if (tick > told_) { // the others came with a snapshot before
            playback_.add_events(tick, bytes.subspan(in.position(), events.size));
        }
        in.skip(events.size);
    }
    Seen now{.number = number, .state = {}};
    if (!read_difference(*from, in, now.state) || in.failed() || in.remaining() != 0 ||
        header.tick <= playback_.newest()) {
        log::error("net", "snapshot {} makes no sense", number);
        end(Ending::Misunderstood);
        return;
    }
    now.state.tick = header.tick;
    now.state.active = header.active;
    told_ = header.tick;
    taken_ = header.taken;
    playback_.add(now.state);
    seen_.push_back(std::move(now));
    if (seen_.size() > kSnapshotsKept) {
        seen_.pop_front();
    }
}

bool Client::tick(World& world) {
    const Result<bool> moved = playback_.tick(world);
    if (!moved) {
        log::error("net", "{}", moved.error().to_string());
        end(Ending::Misunderstood);
        return false;
    }
    return *moved;
}

void Client::end(Ending why) {
    ending_ = why;
    joined_ = false;
    transport_->disconnect(host_);
}

} // namespace nr::net
