#pragma once

// A game with people on other machines (docs/ARQUITETURA.md, section 6.3): this one either hosts it, and
// plays too, or joined it. Everything that apps/near_game does because of the network goes through here.

#include "core/error.h"
#include "core/jobs.h"
#include "game/net/prediction.h"
#include "net/client.h"
#include "net/host.h"
#include "net/transport.h"
#include "sim/assets.h"
#include "sim/input.h"
#include "sim/world.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace game {

// Of a host, when nobody says another.
inline constexpr uint16_t kPort = 47600;

struct Endpoint {
    std::string address;
    uint16_t port = kPort;
};

// "192.168.0.10", "192.168.0.10:47600" or the name of a machine; where it hosts, also "47600" alone.
nr::Result<Endpoint> read_endpoint(std::string_view text);

class Online {
public:
    // `data` is nr::net::data_hash() of the assets of this machine.
    static std::unique_ptr<Online> host(std::unique_ptr<nr::net::ITransport> transport, uint64_t data);
    // `players` of this machine, 1 to 4. The others must outlive it.
    static std::unique_ptr<Online> join(std::unique_ptr<nr::net::ITransport> transport, uint64_t data,
                                        uint8_t players, nr::JobSystem& jobs, nr::Assets& assets);

    bool hosts() const { return host_ != nullptr; }

    // Once per frame, before the ticks. `open` are the slots that the host lets others have. When somebody
    // else's match begins, `world` becomes a copy of it, and match() is another number.
    void update(double seconds, nr::World& world, uint32_t open);

    // The host's World is `world`: always so for who hosts, and after being let in for the others.
    bool in_game() const { return hosts() || client_->joined(); }

    uint32_t match() const { return hosts() ? 0 : client_->match(); }

    nr::net::Ending ending() const { return hosts() ? nr::net::Ending::None : client_->ending(); }

    // The slots that are not for the players of this machine, one bit each.
    uint32_t elsewhere() const;

    // Machines that joined this one.
    size_t guests() const { return hosts() ? host_->guests().size() : 0; }

    // Who hosts goes on simulating: adds what the others want before each tick, and tells them what happened
    // after it. replaced(): the World is another one, such as for another match.
    void add_commands(std::vector<nr::SlotCommand>& commands);
    void after_tick(const nr::World& world);
    void replaced(const nr::World& world);

    // Who joined does this instead of simulating, with what the players here want.
    nr::Result<void> follow(nr::World& world, const std::vector<nr::SlotCommand>& commands);

private:
    Online() = default;

    std::unique_ptr<nr::net::Host> host_; // or the two others
    std::unique_ptr<nr::net::Client> client_;
    std::unique_ptr<Prediction> prediction_;
    std::vector<nr::PlayerCommand> wanted_;
};

} // namespace game
