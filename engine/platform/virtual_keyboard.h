#pragma once

// A keyboard made of code, like VirtualGamepad: what it does goes through SDL and Platform::poll. For tests.

#include "input/devices.h"
#include "platform/platform.h"

#include <deque>
#include <string>

namespace nr::platform {

class VirtualKeyboard {
public:
    // The Platform must outlive it.
    explicit VirtualKeyboard(Platform& platform) { static_cast<void>(platform); } // proves SDL is running

    // Seen by the next poll(). A letter is the one printed on the key.
    void set(input::Key key, bool down);
    // Only as text, as an input method gives it.
    void type(const std::string& utf8);

private:
    std::deque<std::string> typed_; // SDL reads them at the poll, and adding one must not move the others
};

} // namespace nr::platform
