#pragma once

// A network inside the process: one host and any number of clients, as far apart and as unreliable as asked.
// The same seed and the same calls give the same deliveries, so a test of a bad network can be repeated. All
// the ends must be updated with the same clock.

#include "net/transport.h"

#include <cstdint>
#include <memory>

namespace nr::net {

class Loopback {
public:
    struct Conditions {
        double delay_s = 0.0;   // one way
        double jitter_s = 0.0;  // up to this much more, different for each message
        float loss = 0.f;       // part of the messages lost, 0 to 0.9; the reliable ones are sent again
        double timeout_s = 5.0; // until someone who vanished counts as gone
    };

    explicit Loopback(const Conditions& conditions, uint64_t seed = 1);
    ~Loopback();
    Loopback(const Loopback&) = delete;
    Loopback& operator=(const Loopback&) = delete;
    Loopback(Loopback&&) = delete;
    Loopback& operator=(Loopback&&) = delete;

    // The two ends, which must be gone before the Loopback is. Destroying one is like pulling the cable: the
    // other side notices after the timeout.
    std::unique_ptr<ITransport> host(); // only one at a time
    std::unique_ptr<ITransport> join(); // starts to connect; without a host, the attempt times out

    // From now on, for what is sent from now on.
    void set_conditions(const Conditions& conditions);

private:
    struct State;
    class End;
    std::unique_ptr<State> state_;
};

} // namespace nr::net
