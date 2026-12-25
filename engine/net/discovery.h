#pragma once

// Finding the games of the local network without typing an address. Who looks asks the whole network twice a
// second, and whoever hosts answers only to them: the firewall of who looks needs no permission for that.

#include "core/error.h"
#include "data/reflect.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace nr::net {

inline constexpr uint16_t kDiscoveryPort = 47601;

// What a host says of its game.
struct Announcement {
    std::string name;      // of the game, for people; at most kLongestName bytes
    uint16_t port = 0;     // where it lets others in
    uint8_t players = 0;   // already in it
    uint8_t room = 0;      // for how many more
    uint64_t data = 0;     // data_hash(): with another one, it would refuse
    uint32_t protocol = 0; // filled by Beacon; as above
};
NR_REFLECT(Announcement, name, port, players, room, data, protocol)

inline constexpr size_t kLongestName = 64;

// Of the host.
class Beacon {
public:
    struct Desc {
        std::string address; // as in Enet::HostDesc
        uint16_t port = kDiscoveryPort;
    };

    // Several can be open on one machine.
    static Result<Beacon> open(const Desc& desc);
    ~Beacon();
    Beacon(Beacon&&) noexcept;
    Beacon& operator=(Beacon&&) noexcept;
    Beacon(const Beacon&) = delete;
    Beacon& operator=(const Beacon&) = delete;

    // Once per frame: answers who asked since the last time.
    void update(const Announcement& game);

private:
    struct State;
    explicit Beacon(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

// Of who wants to join.
class Finder {
public:
    struct Desc {
        std::vector<std::string> ask; // addresses; none for everybody on every network of this machine
        uint16_t port = kDiscoveryPort;
    };

    struct Found {
        std::string address; // for Enet::JoinDesc, with game.port
        Announcement game;
        bool fits = false;  // the same version and the same data as here
        double heard = 0.0; // when, in the seconds of update()
    };

    // `data` is data_hash() of this machine's assets.
    static Result<Finder> open(const Desc& desc, uint64_t data);
    ~Finder();
    Finder(Finder&&) noexcept;
    Finder& operator=(Finder&&) noexcept;
    Finder(const Finder&) = delete;
    Finder& operator=(const Finder&) = delete;

    // Once per frame, with a time that only goes forward.
    void update(double seconds);

    // By name, then by address and port. A game that stops answering leaves in a second and a half.
    std::span<const Found> games() const;

private:
    struct State;
    explicit Finder(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

// The IPv4 addresses of this machine that others may reach, such as "192.168.0.10", and not 127.0.0.1. The
// most likely one comes first.
// Empty without a network.
std::vector<std::string> local_addresses();

// What this computer is called, or empty.
std::string machine_name();

} // namespace nr::net
