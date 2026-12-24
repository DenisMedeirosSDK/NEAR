#pragma once

// State machines as data (docs/ARQUITETURA.md, section 4.5). The state is an enum in a component, so
// snapshots, replays and dumps carry it like any other field; the transitions are a constexpr table:
//
//   constexpr Transition<DoorState, DoorTrigger> kDoorTable[] = {
//       {DoorState::Closed, DoorTrigger::Use, DoorState::Opening},
//       {DoorState::Opening, DoorTrigger::Finished, DoorState::Open},
//   };
//   static_assert(valid_table(kDoorTable));
//
//   if (advance(kDoorTable, door.state, DoorTrigger::Use)) { ... }  // it changed

#include <cstddef>

namespace nr {

template <class State, class Trigger>
struct Transition {
    State from;
    Trigger on;
    State to;
};

// Takes the transition for `trigger`. False, leaving the state as it is, when the table has none: a trigger
// that means nothing in a state is ignored.
template <class State, class Trigger, size_t N>
constexpr bool advance(const Transition<State, Trigger> (&table)[N], State& state, Trigger trigger) {
    for (const Transition<State, Trigger>& transition : table) {
        if (transition.from == state && transition.on == trigger) {
            state = transition.to;
            return true;
        }
    }
    return false;
}

// One answer for each state and trigger. For a static_assert next to the table.
template <class State, class Trigger, size_t N>
constexpr bool valid_table(const Transition<State, Trigger> (&table)[N]) {
    for (size_t i = 0; i < N; ++i) {
        for (size_t j = i + 1; j < N; ++j) {
            if (table[i].from == table[j].from && table[i].on == table[j].on) {
                return false;
            }
        }
    }
    return true;
}

} // namespace nr
