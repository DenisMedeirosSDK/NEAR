#include "game/net/online.h"

#include "core/assert.h"
#include "game/sim/buttons.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <system_error>
#include <utility>

namespace game {

nr::Result<Endpoint> read_endpoint(std::string_view text) {
    Endpoint endpoint;
    const size_t colon = text.rfind(':');
    const bool only_port = colon == std::string_view::npos && !text.empty() &&
                           text.find_first_not_of("0123456789") == std::string_view::npos;
    const std::string_view port = only_port                         ? text
                                  : colon != std::string_view::npos ? text.substr(colon + 1)
                                                                    : std::string_view();
    if (only_port || colon != std::string_view::npos) {
        const auto [end, wrong] = std::from_chars(port.data(), port.data() + port.size(), endpoint.port);
        if (wrong != std::errc{} || end != port.data() + port.size() || endpoint.port == 0) {
            return nr::fail("'{}' is not a port, use 1..65535", port);
        }
    }
    endpoint.address = only_port ? std::string_view() : text.substr(0, colon);
    if (endpoint.address.find_first_of(": /") != std::string::npos) {
        return nr::fail("'{}' is not an address, use one such as 192.168.0.10", endpoint.address);
    }
    return endpoint;
}

std::unique_ptr<Online> Online::host(std::unique_ptr<nr::net::ITransport> transport, uint64_t data) {
    std::unique_ptr<Online> online(new Online());
    // When a match starts is for who hosts to say.
    online->host_ = std::make_unique<nr::net::Host>(std::move(transport),
                                                    nr::net::Host::Desc{.data = data, .buttons = ~kStart});
    return online;
}

std::unique_ptr<Online> Online::join(std::unique_ptr<nr::net::ITransport> transport, uint64_t data,
                                     uint8_t players, nr::JobSystem& jobs, nr::Assets& assets) {
    std::unique_ptr<Online> online(new Online());
    online->client_ = std::make_unique<nr::net::Client>(
        std::move(transport), nr::net::Client::Desc{.data = data, .players = players});
    online->prediction_ = std::make_unique<Prediction>(jobs, assets);
    return online;
}

void Online::update(double seconds, nr::World& world, uint32_t open) {
    if (hosts()) {
        host_->update(seconds, world, open);
    } else {
        client_->update(seconds, world);
    }
}

uint32_t Online::elsewhere() const {
    return hosts() ? host_->taken() : ~client_->slots();
}

void Online::add_commands(std::vector<nr::SlotCommand>& commands) {
    NR_ASSERT(hosts(), "who joined follows");
    host_->commands(commands);
}

void Online::after_tick(const nr::World& world) {
    host_->after_tick(world);
}

void Online::replaced(const nr::World& world) {
    host_->send_state(world);
}

nr::Result<void> Online::follow(nr::World& world, const std::vector<nr::SlotCommand>& commands) {
    NR_ASSERT(!hosts() && in_game(), "only who is in somebody else's game follows it");
    if (ending() != nr::net::Ending::None) {
        return {}; // it stays as it is
    }
    wanted_.clear();
    for (uint32_t left = client_->slots(); left != 0; left &= left - 1) {
        const auto slot = static_cast<uint8_t>(std::countr_zero(left));
        const auto found = std::ranges::find(commands, slot, &nr::SlotCommand::slot);
        wanted_.push_back(found != commands.end() ? found->command : nr::PlayerCommand{});
    }
    client_->send(wanted_);
    client_->tick(world);
    return prediction_->tick(*client_, wanted_, world);
}

} // namespace game
