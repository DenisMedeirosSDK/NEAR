#include "sim/fsm.h"

#include <doctest/doctest.h>

#include <cstdint>

namespace {

enum class Lamp : uint8_t { Off, On, Broken };
enum class Act : uint8_t { Switch, Hit };

constexpr nr::Transition<Lamp, Act> kLamp[] = {
    {Lamp::Off, Act::Switch, Lamp::On},
    {Lamp::On, Act::Switch, Lamp::Off},
    {Lamp::Off, Act::Hit, Lamp::Broken},
    {Lamp::On, Act::Hit, Lamp::Broken},
};
static_assert(nr::valid_table(kLamp));

constexpr nr::Transition<Lamp, Act> kTwoAnswers[] = {
    {Lamp::Off, Act::Switch, Lamp::On},
    {Lamp::Off, Act::Switch, Lamp::Broken},
};
static_assert(!nr::valid_table(kTwoAnswers));

} // namespace

TEST_CASE("fsm: follows the table and ignores what it does not have") {
    Lamp lamp = Lamp::Off;
    CHECK(nr::advance(kLamp, lamp, Act::Switch));
    CHECK(lamp == Lamp::On);
    CHECK(nr::advance(kLamp, lamp, Act::Switch));
    CHECK(lamp == Lamp::Off);
    CHECK(nr::advance(kLamp, lamp, Act::Hit));
    CHECK_FALSE(nr::advance(kLamp, lamp, Act::Switch)); // nothing leaves Broken
    CHECK(lamp == Lamp::Broken);
}
