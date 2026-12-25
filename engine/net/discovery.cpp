#include "net/discovery.h"

#include "data/binary.h"
#include "net/protocol.h"

#include <enet/enet.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <tuple>
#include <utility>

#ifdef _WIN32
#include <iphlpapi.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#endif

namespace nr::net {

namespace {

constexpr double kSecondsBetweenQuestions = 0.5;
constexpr double kSecondsToForget = 1.5;
constexpr size_t kMostGames = 32;          // or a machine gone mad would fill the memory
constexpr int kMostPerUpdate = 64;         // the same, for the time
constexpr uint32_t kQuestion = 0x4E455251; // "NERQ"
constexpr uint32_t kAnswer = 0x4E455241;   // "NERA"

struct Datagram {
    ENetAddress from{};
    std::span<const std::byte> bytes;
};

// A UDP socket that never waits.
class Socket {
public:
    Socket() = default;

    ~Socket() {
        if (socket_ != ENET_SOCKET_NULL) {
            enet_socket_destroy(socket_);
        }
        if (started_) {
            enet_deinitialize();
        }
    }

    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    Socket(Socket&&) = delete;
    Socket& operator=(Socket&&) = delete;

    bool open(const ENetAddress& address) {
        started_ = enet_initialize() == 0;
        socket_ = started_ ? enet_socket_create(ENET_SOCKET_TYPE_DATAGRAM) : ENET_SOCKET_NULL;
        return socket_ != ENET_SOCKET_NULL &&
               enet_socket_set_option(socket_, ENET_SOCKOPT_NONBLOCK, 1) == 0 &&
               enet_socket_set_option(socket_, ENET_SOCKOPT_BROADCAST, 1) == 0 &&
               enet_socket_set_option(socket_, ENET_SOCKOPT_REUSEADDR, 1) == 0 &&
               enet_socket_bind(socket_, &address) == 0;
    }

    // Nothing to do when it fails: the question is asked again.
    void send(const ENetAddress& to, std::span<const std::byte> bytes) {
        ENetBuffer buffer{};
        buffer.data =
            const_cast<std::byte*>(bytes.data()); // NOLINT(cppcoreguidelines-pro-type-const-cast): C API
        buffer.dataLength = bytes.size();
        enet_socket_send(socket_, &to, &buffer, 1);
    }

    // Empty when there is none left. An error counts as one, without bytes: on Windows, the answer that the
    // other side is closed comes as the error of a later read.
    std::optional<Datagram> receive() {
        Datagram datagram;
        ENetBuffer buffer{};
        buffer.data = bytes_.data();
        buffer.dataLength = bytes_.size();
        const int size = enet_socket_receive(socket_, &datagram.from, &buffer, 1);
        if (size == 0) {
            return std::nullopt;
        }
        datagram.bytes = std::span(bytes_).first(static_cast<size_t>(std::max(size, 0)));
        return datagram;
    }

private:
    ENetSocket socket_ = ENET_SOCKET_NULL;
    bool started_ = false;
    std::array<std::byte, 512> bytes_{};
};

// For the screen: it comes from another machine, and the letters of its system may be others.
std::string printable(std::string name) {
    name.resize(std::min(name.size(), kLongestName));
    std::ranges::replace_if(name, [](char c) { return c < ' ' || c > '~'; }, '?');
    return name;
}

std::string text_of(const ENetAddress& address) {
    std::array<char, 64> text{};
    return enet_address_get_host_ip(&address, text.data(), text.size()) == 0 ? text.data() : std::string();
}

// Of each network that this machine is on, in the byte order of the network: the machine's own address. On
// Windows, first those with a way out: the ones without it are usually of virtual machines.
std::vector<uint32_t> own_addresses() {
    std::vector<uint32_t> addresses;
#ifdef _WIN32
    constexpr ULONG kFlags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER |
                             GAA_FLAG_SKIP_FRIENDLY_NAME | GAA_FLAG_INCLUDE_GATEWAYS;
    std::ptrdiff_t with_way_out = 0;
    std::vector<std::byte> memory(size_t{16} * 1024);
    ULONG size = static_cast<ULONG>(memory.size());
    auto* first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
    ULONG error = GetAdaptersAddresses(AF_INET, kFlags, nullptr, first, &size);
    if (error == ERROR_BUFFER_OVERFLOW) {
        memory.resize(size);
        first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
        error = GetAdaptersAddresses(AF_INET, kFlags, nullptr, first, &size);
    }
    for (const auto* adapter = error == NO_ERROR ? first : nullptr; adapter != nullptr;
         adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
            continue;
        }
        for (const auto* one = adapter->FirstUnicastAddress; one != nullptr; one = one->Next) {
            const auto* address = reinterpret_cast<const sockaddr_in*>(one->Address.lpSockaddr);
            if (adapter->FirstGatewayAddress != nullptr) {
                addresses.insert(addresses.begin() + with_way_out++, address->sin_addr.s_addr);
            } else {
                addresses.push_back(address->sin_addr.s_addr);
            }
        }
    }
#else
    ifaddrs* first = nullptr;
    if (getifaddrs(&first) != 0) {
        return addresses;
    }
    for (const ifaddrs* one = first; one != nullptr; one = one->ifa_next) {
        const bool up = (one->ifa_flags & IFF_UP) != 0 && (one->ifa_flags & IFF_LOOPBACK) == 0;
        if (up && one->ifa_addr != nullptr && one->ifa_addr->sa_family == AF_INET) {
            addresses.push_back(reinterpret_cast<const sockaddr_in*>(one->ifa_addr)->sin_addr.s_addr);
        }
    }
    freeifaddrs(first);
#endif
    return addresses;
}

template <class T>
std::vector<std::byte> write(uint32_t kind, const T& message) {
    data::BinaryWriter out;
    out.pod(kind);
    data::save(out, message);
    return std::move(out.bytes);
}

std::optional<Announcement> read_answer(std::span<const std::byte> bytes) {
    data::BinaryReader in(bytes);
    Announcement game;
    const auto kind = in.pod<uint32_t>();
    if (in.failed() || kind != kAnswer) {
        return std::nullopt;
    }
    data::load(in, game);
    if (in.failed() || in.remaining() != 0 || game.port == 0 || game.name.size() > kLongestName) {
        return std::nullopt;
    }
    game.name = printable(std::move(game.name));
    return game;
}

} // namespace

struct Beacon::State {
    Socket socket;
};

Beacon::Beacon(std::unique_ptr<State> state)
    : state_(std::move(state)) {}

Beacon::~Beacon() = default;
Beacon::Beacon(Beacon&&) noexcept = default;
Beacon& Beacon::operator=(Beacon&&) noexcept = default;

Result<Beacon> Beacon::open(const Desc& desc) {
    ENetAddress address{.host = ENET_HOST_ANY, .port = desc.port};
    if (!desc.address.empty() && enet_address_set_host_ip(&address, desc.address.c_str()) != 0) {
        return fail("'{}' is not an address, use one such as 192.168.0.10", desc.address);
    }
    auto state = std::make_unique<State>();
    if (!state->socket.open(address)) {
        return fail("port {} cannot be used, so nobody will find this game without its address", desc.port);
    }
    return Beacon(std::move(state));
}

void Beacon::update(const Announcement& game) {
    for (int i = 0; i < kMostPerUpdate; ++i) {
        const std::optional<Datagram> asked = state_->socket.receive();
        if (!asked) {
            return;
        }
        data::BinaryReader in(asked->bytes);
        const auto kind = in.pod<uint32_t>();
        if (in.failed() || kind != kQuestion || in.remaining() != 0) {
            continue;
        }
        Announcement answer = game;
        answer.name = printable(std::move(answer.name));
        answer.protocol = kProtocol;
        state_->socket.send(asked->from, write(kAnswer, answer));
    }
}

struct Finder::State {
    struct Way {
        std::unique_ptr<Socket> socket;
        ENetAddress to{};
    };

    // One for each network: a broadcast only leaves through that of the address it is sent from.
    std::vector<Way> ways;
    uint64_t data = 0;
    std::optional<double> asked;
    std::vector<Found> games;

    void hear(const Datagram& answer, double seconds) {
        const std::optional<Announcement> game = read_answer(answer.bytes);
        if (!game) {
            return;
        }
        Found found{.address = text_of(answer.from),
                    .game = *game,
                    .fits = game->protocol == kProtocol && game->data == data,
                    .heard = seconds};
        const auto known = std::ranges::find_if(games, [&](const Found& other) {
            return other.address == found.address && other.game.port == found.game.port;
        });
        if (known != games.end()) {
            *known = std::move(found);
        } else if (games.size() < kMostGames) {
            games.push_back(std::move(found));
        }
    }
};

Finder::Finder(std::unique_ptr<State> state)
    : state_(std::move(state)) {}

Finder::~Finder() = default;
Finder::Finder(Finder&&) noexcept = default;
Finder& Finder::operator=(Finder&&) noexcept = default;

Result<Finder> Finder::open(const Desc& desc, uint64_t data) {
    auto state = std::make_unique<State>();
    state->data = data;
    const auto add = [&](uint32_t from, const ENetAddress& to) {
        auto socket = std::make_unique<Socket>();
        if (socket->open({.host = from, .port = 0})) {
            state->ways.push_back({.socket = std::move(socket), .to = to});
        }
    };
    for (const std::string& address : desc.ask) {
        ENetAddress to{.host = 0, .port = desc.port};
        if (enet_address_set_host_ip(&to, address.c_str()) != 0) {
            return fail("'{}' is not an address, use one such as 192.168.0.10", address);
        }
        add(ENET_HOST_ANY, to);
    }
    if (desc.ask.empty()) {
        const ENetAddress everybody{.host = ENET_HOST_BROADCAST, .port = desc.port};
        for (const uint32_t own : own_addresses()) {
            add(own, everybody);
        }
    }
    if (state->ways.empty()) {
        return fail("this machine is not on any network");
    }
    return Finder(std::move(state));
}

void Finder::update(double seconds) {
    for (const State::Way& way : state_->ways) {
        for (int i = 0; i < kMostPerUpdate; ++i) {
            const std::optional<Datagram> answer = way.socket->receive();
            if (!answer) {
                break;
            }
            state_->hear(*answer, seconds);
        }
    }
    std::erase_if(state_->games, [&](const Found& game) { return seconds - game.heard > kSecondsToForget; });
    std::ranges::sort(state_->games, {}, [](const Found& found) {
        return std::tie(found.game.name, found.address, found.game.port);
    });
    if (!state_->asked || seconds - *state_->asked >= kSecondsBetweenQuestions) {
        state_->asked = seconds;
        data::BinaryWriter question;
        question.pod(kQuestion);
        for (const State::Way& way : state_->ways) {
            way.socket->send(way.to, question.bytes);
        }
    }
}

std::span<const Finder::Found> Finder::games() const {
    return state_->games;
}

std::vector<std::string> local_addresses() {
    std::vector<std::string> all;
    for (const uint32_t own : own_addresses()) {
        all.push_back(text_of({.host = own, .port = 0}));
    }
    return all;
}

std::string machine_name() {
    std::string name;
    if (enet_initialize() == 0) {
        std::array<char, 256> text{};
        if (gethostname(text.data(), static_cast<int>(text.size() - 1)) == 0) {
            name = text.data();
        }
        enet_deinitialize();
    }
    return name;
}

} // namespace nr::net
