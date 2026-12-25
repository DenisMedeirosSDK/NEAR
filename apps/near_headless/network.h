#pragma once

#include <cstdint>
#include <string>

// A host and its clients in one process, on a network in memory, all of them played by bots: what `near net`
// runs. Says in text what each client got and how well it saw the game.
struct NetworkOptions {
    std::string scene;
    std::string assets;
    uint64_t ticks = 1800;
    uint64_t seed = 1;
    uint64_t clients = 1;
    uint64_t host_players = 1;
    double delay_ms = 0.0; // one way
    double jitter_ms = 0.0;
    double loss_percent = 0.0;
};

// The exit code: 0 only when every client saw every tick with its events.
int run_network(const NetworkOptions& options);

// Lists the games that others host on the local network: near net --find.
int find_games(const std::string& assets, double seconds);
