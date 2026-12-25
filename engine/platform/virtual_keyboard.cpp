#include "platform/virtual_keyboard.h"

#include "core/assert.h"

#include <SDL3/SDL.h>

#include <utility>

namespace nr::platform {

namespace {

using input::Key;

struct Codes {
    SDL_Scancode place = SDL_SCANCODE_UNKNOWN;
    SDL_Keycode printed = SDLK_UNKNOWN;
};

Codes codes_of(Key key) {
    if (key >= Key::A && key <= Key::Z) {
        const int letter = std::to_underlying(key) - std::to_underlying(Key::A);
        return {.place = static_cast<SDL_Scancode>(SDL_SCANCODE_A + letter),
                .printed = SDLK_A + static_cast<SDL_Keycode>(letter)};
    }
    switch (key) {
    case Key::Enter:
        return {.place = SDL_SCANCODE_RETURN, .printed = SDLK_RETURN};
    case Key::Escape:
        return {.place = SDL_SCANCODE_ESCAPE, .printed = SDLK_ESCAPE};
    case Key::Tab:
        return {.place = SDL_SCANCODE_TAB, .printed = SDLK_TAB};
    case Key::Backspace:
        return {.place = SDL_SCANCODE_BACKSPACE, .printed = SDLK_BACKSPACE};
    case Key::Delete:
        return {.place = SDL_SCANCODE_DELETE, .printed = SDLK_DELETE};
    case Key::Home:
        return {.place = SDL_SCANCODE_HOME, .printed = SDLK_HOME};
    case Key::End:
        return {.place = SDL_SCANCODE_END, .printed = SDLK_END};
    case Key::LeftShift:
        return {.place = SDL_SCANCODE_LSHIFT, .printed = SDLK_LSHIFT};
    case Key::LeftCtrl:
        return {.place = SDL_SCANCODE_LCTRL, .printed = SDLK_LCTRL};
    case Key::RightCtrl:
        return {.place = SDL_SCANCODE_RCTRL, .printed = SDLK_RCTRL};
    default:
        return {};
    }
}

} // namespace

void VirtualKeyboard::set(input::Key key, bool down) {
    const Codes codes = codes_of(key);
    NR_ASSERT(codes.place != SDL_SCANCODE_UNKNOWN, "key {} is not in the virtual keyboard's list",
              std::to_underlying(key));
    SDL_Event event{};
    event.key.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = codes.place;
    event.key.key = codes.printed;
    event.key.down = down;
    SDL_PushEvent(&event);
}

void VirtualKeyboard::type(const std::string& utf8) {
    typed_.push_back(utf8);
    SDL_Event event{};
    event.text.type = SDL_EVENT_TEXT_INPUT;
    event.text.text = typed_.back().c_str();
    SDL_PushEvent(&event);
}

} // namespace nr::platform
