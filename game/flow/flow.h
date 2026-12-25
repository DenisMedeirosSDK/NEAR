#pragma once

// The program from the title to the end of a match and back: which screen is on, who moves in its menu, and
// what the simulation receives meanwhile. It knows no window and draws nothing; describe() is what
// assets/ui/menu.rml shows. The transitions are the table at the top of flow.cpp.

#include "data/json.h"
#include "data/reflect.h"
#include "game/config/settings.h"
#include "game/input/menu.h"
#include "game/input/players.h"
#include "game/sim/bot.h"
#include "input/devices.h"
#include "sim/input.h"
#include "sim/world.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace game {

enum class Screen : uint8_t {
    Title,
    TitleOptions,
    Network,    // the games that others host, or one from here
    Address,    // of a game that is not on the list
    Connecting, // to somebody else's game
    Problem,    // why a game over the network is over, or never was
    Lobby,
    Playing,
    Paused,
    PauseOptions,
    Results
};
NR_ENUM(Screen, Title, TitleOptions, Network, Address, Connecting, Problem, Lobby, Playing, Paused,
        PauseOptions, Results)

// The lines of the menus.
enum class Item : uint8_t {
    None,
    Play,
    Network,
    Create,
    Game, // one of the list
    Address,
    Options,
    Quit,
    Start,
    Bots,
    Back,
    Volume,
    Effects,
    Music,
    Resume,
    Leave,
    Again
};
NR_ENUM(Item, None, Play, Network, Create, Game, Address, Options, Quit, Start, Bots, Back, Volume, Effects,
        Music, Resume, Leave, Again)

// Of a game over the network.
enum class Side : uint8_t {
    Alone, // there is none
    Host,
    Guest // the game is somebody else's, who says when a match starts
};

NR_ENUM(Side, Alone, Host, Guest)

// What the program knows of the network.
struct Network {
    struct Game {
        std::string name;
        std::string address;
        uint16_t port = 47600; // kPort of game/net/online.h
        uint8_t players = 0;
        uint8_t room = 0;
    };

    Side side = Side::Alone;
    uint32_t elsewhere = 0;  // the slots of players on other machines, one bit each
    bool in_game = false;    // a guest that was let in
    std::string problem;     // why it is over, by the names of nr::net::Ending, or "port"; empty until then
    std::vector<Game> games; // that others host; looked for while the screen is Network
    std::string address;     // of this machine, for others to type
};

enum class FlowTrigger : uint8_t {
    Join,
    Network,
    Address,
    Connect,
    Enter,
    Fail,
    Options,
    Back,
    Start,
    Pause,
    Resume,
    Finish,
    Again,
    Leave
};

class Flow {
public:
    // Title, or Playing to go straight to the match. `bots` play by themselves, in the last of the slots.
    Flow(Screen first, uint8_t bots, Settings settings);

    // What only the program can do.
    struct Outcome {
        bool quit = false;
        bool new_session = false;      // the simulation starts again from the scene
        bool settings_changed = false; // and the menu that changes them was left
        bool host = false;             // lets others in from now on
        // Somebody else's game, with everybody who is in LocalPlayers.
        std::optional<Network::Game> join;
        bool leave_network = false; // the game over the network is over for this machine
    };

    // Before update(), whenever something changed.
    void set_network(const Network& network);

    // The slots that nobody has, people or bots, one bit each.
    uint32_t free_slots(const LocalPlayers& players) const;
    // Those of the bots of this machine.
    uint32_t bot_slots(const LocalPlayers& players) const;

    // Once per frame. Also moves `players`: who joins, who lost the device, and what they press in the game.
    // `mouse_busy` as in LocalPlayers.
    Outcome update(const nr::input::Devices& devices, float seconds, bool mouse_busy, const nr::World& world,
                   LocalPlayers& players);

    // What the next tick receives, ordered by slot.
    void commands(const nr::World& world, LocalPlayers& players, std::vector<nr::SlotCommand>& out);

    // While paused, no tick runs. Over the network the others go on, and who paused stands still.
    bool simulates() const { return network_.side != Side::Alone || !paused(); }

    Screen screen() const { return screen_; }

    Item item() const;

    uint8_t bots() const { return bots_; }

    const Settings& settings() const { return settings_; }

    // Whose pause it is, which nobody else ends. Empty when anybody can.
    std::optional<uint8_t> owner() const { return owner_; }

    // The data of ui/menu.rml, as in ui/menu.json.
    nr::json::Value describe(const nr::World& world, const LocalPlayers& players) const;

private:
    bool paused() const { return screen_ == Screen::Paused || screen_ == Screen::PauseOptions; }

    // For this machine, one bit each: people take the lowest, bots the highest.
    uint32_t slots_here() const;
    std::span<const Item> items() const;
    void go(FlowTrigger trigger, Outcome& outcome, LocalPlayers& players);
    void choose(const MenuPress& press, Outcome& outcome, LocalPlayers& players);
    void adjust(int32_t by, LocalPlayers& players);
    void edit_address(const MenuPress& press, bool erases, Outcome& outcome, LocalPlayers& players);
    void type_address(const nr::input::Keyboard& keyboard);
    void set_digit(int32_t value);
    void connect(const Network::Game& game, Outcome& outcome, LocalPlayers& players);
    void follow_network(const nr::World& world, Outcome& outcome, LocalPlayers& players);
    // One of the list, when it is chosen.
    const Network::Game* chosen_game() const;
    bool may_use(uint32_t device, const LocalPlayers& players) const;
    void pause_for_the_lost(Outcome& outcome, LocalPlayers& players);

    Screen screen_;
    uint8_t bots_;
    Network network_;
    std::string problem_;
    std::vector<Item> network_items_{Item::Create, Item::Address, Item::Back}; // with the games in between
    std::array<uint8_t, 12> digits_{}; // of the address: 192.168.000.010
    size_t digit_ = 0;                 // the one that changes
    Bots brains_;
    Settings settings_;
    Settings saved_;
    MenuReader reader_;
    size_t selected_ = 0;
    std::optional<uint8_t> owner_;
    uint32_t lost_ = 0;  // the slots without a device, one bit each
    bool again_ = false; // another match was asked for and did not start yet
};

} // namespace game
