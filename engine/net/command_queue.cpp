#include "net/command_queue.h"

#include "core/assert.h"

#include <algorithm>
#include <utility>

namespace nr::net {

namespace {

constexpr int32_t kTicksToWatch = 60;
constexpr size_t kMostWaiting = 60; // more than a second behind is of no use

} // namespace

PlayerCommand at_rest(const PlayerCommand& last) {
    return {.yaw = last.yaw, .pitch = last.pitch};
}

CommandQueue::CommandQueue(size_t players)
    : last_(players) {}

void CommandQueue::push(uint32_t tick, std::span<const PlayerCommand> commands) {
    NR_ASSERT(commands.size() == last_.size(), "{} commands for {} players", commands.size(), last_.size());
    if (tick <= taken_) {
        return;
    }
    waiting_.try_emplace(tick, commands.begin(), commands.end());
    while (waiting_.size() > kMostWaiting) {
        skip();
    }
}

std::span<const PlayerCommand> CommandQueue::next() {
    if (!started_) {
        if (waiting_.size() <= kSpare) {
            return last_;
        }
        started_ = true;
    }
    fewest_ = std::min(fewest_, waiting_.size());
    if (++watched_ == kTicksToWatch) {
        if (fewest_ > kSpare + 1) {
            skip(); // one a second: nobody notices
        }
        fewest_ = SIZE_MAX;
        watched_ = 0;
    }
    if (waiting_.empty()) {
        ++missed_;
        if (++silent_ > kTicksToRepeat) {
            std::ranges::transform(last_, last_.begin(), at_rest);
        }
        return last_;
    }
    silent_ = 0;
    const auto first = waiting_.begin();
    taken_ = first->first;
    last_ = std::move(first->second);
    waiting_.erase(first);
    return last_;
}

// A button that went down only in the tick that is left out goes down in the one after it.
void CommandQueue::skip() {
    const auto first = waiting_.begin();
    const auto second = std::next(first);
    if (second == waiting_.end()) {
        return;
    }
    for (size_t i = 0; i < last_.size(); ++i) {
        second->second[i].buttons |= first->second[i].buttons & ~last_[i].buttons;
    }
    taken_ = first->first;
    waiting_.erase(first);
}

} // namespace nr::net
