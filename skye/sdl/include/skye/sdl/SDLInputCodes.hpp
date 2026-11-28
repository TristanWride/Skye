#pragma once

#include "skye/input/InputCodes.hpp"

#include <optional>

namespace skye::input {

// Translation between Skye's input codes and SDL 3's. SDL values are passed as plain ints (an SDL_Scancode, or an
// SDL_BUTTON_* index) so this header does not pull in SDL. Every Skye key and button has an SDL equivalent.

// Returns the Skye key for an SDL_Scancode, or Key::Unknown if Skye has none.
[[nodiscard]] Key KeyFromSDLScancode( int scancode ) noexcept;

// Returns the SDL_Scancode for a key, or SDL_SCANCODE_UNKNOWN (0) for Key::Unknown and out-of-range values.
[[nodiscard]] int SDLScancodeFromKey( Key key ) noexcept;

// Returns the Skye button for an SDL_BUTTON_* index, or nothing if Skye has none.
[[nodiscard]] std::optional<MouseButton> MouseButtonFromSDL( int button ) noexcept;

// Returns the SDL_BUTTON_* index for a button, or 0 (no button) for out-of-range values.
[[nodiscard]] int SDLButtonFromMouseButton( MouseButton button ) noexcept;

}
