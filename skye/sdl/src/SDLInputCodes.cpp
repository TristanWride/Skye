#include "skye/sdl/SDLInputCodes.hpp"

#include <SDL3/SDL.h>

#include <array>
#include <cstddef>

namespace skye::sdl {

using input::Key;
using input::KEY_COUNT;
using input::MOUSE_BUTTON_COUNT;
using input::MouseButton;

namespace {

struct KeyMapping {
  SDL_Scancode scancode;
  Key          key;
};

/// One entry per Skye key; both lookup directions are built from it.
constexpr auto KEY_MAPPINGS = std::to_array<KeyMapping>( {
  { SDL_SCANCODE_A, Key::A },
  { SDL_SCANCODE_B, Key::B },
  { SDL_SCANCODE_C, Key::C },
  { SDL_SCANCODE_D, Key::D },
  { SDL_SCANCODE_E, Key::E },
  { SDL_SCANCODE_F, Key::F },
  { SDL_SCANCODE_G, Key::G },
  { SDL_SCANCODE_H, Key::H },
  { SDL_SCANCODE_I, Key::I },
  { SDL_SCANCODE_J, Key::J },
  { SDL_SCANCODE_K, Key::K },
  { SDL_SCANCODE_L, Key::L },
  { SDL_SCANCODE_M, Key::M },
  { SDL_SCANCODE_N, Key::N },
  { SDL_SCANCODE_O, Key::O },
  { SDL_SCANCODE_P, Key::P },
  { SDL_SCANCODE_Q, Key::Q },
  { SDL_SCANCODE_R, Key::R },
  { SDL_SCANCODE_S, Key::S },
  { SDL_SCANCODE_T, Key::T },
  { SDL_SCANCODE_U, Key::U },
  { SDL_SCANCODE_V, Key::V },
  { SDL_SCANCODE_W, Key::W },
  { SDL_SCANCODE_X, Key::X },
  { SDL_SCANCODE_Y, Key::Y },
  { SDL_SCANCODE_Z, Key::Z },

  { SDL_SCANCODE_0, Key::Num0 },
  { SDL_SCANCODE_1, Key::Num1 },
  { SDL_SCANCODE_2, Key::Num2 },
  { SDL_SCANCODE_3, Key::Num3 },
  { SDL_SCANCODE_4, Key::Num4 },
  { SDL_SCANCODE_5, Key::Num5 },
  { SDL_SCANCODE_6, Key::Num6 },
  { SDL_SCANCODE_7, Key::Num7 },
  { SDL_SCANCODE_8, Key::Num8 },
  { SDL_SCANCODE_9, Key::Num9 },

  { SDL_SCANCODE_F1, Key::F1 },
  { SDL_SCANCODE_F2, Key::F2 },
  { SDL_SCANCODE_F3, Key::F3 },
  { SDL_SCANCODE_F4, Key::F4 },
  { SDL_SCANCODE_F5, Key::F5 },
  { SDL_SCANCODE_F6, Key::F6 },
  { SDL_SCANCODE_F7, Key::F7 },
  { SDL_SCANCODE_F8, Key::F8 },
  { SDL_SCANCODE_F9, Key::F9 },
  { SDL_SCANCODE_F10, Key::F10 },
  { SDL_SCANCODE_F11, Key::F11 },
  { SDL_SCANCODE_F12, Key::F12 },

  { SDL_SCANCODE_UP, Key::Up },
  { SDL_SCANCODE_DOWN, Key::Down },
  { SDL_SCANCODE_LEFT, Key::Left },
  { SDL_SCANCODE_RIGHT, Key::Right },

  { SDL_SCANCODE_SPACE, Key::Space },
  { SDL_SCANCODE_RETURN, Key::Enter },
  { SDL_SCANCODE_ESCAPE, Key::Escape },
  { SDL_SCANCODE_TAB, Key::Tab },
  { SDL_SCANCODE_BACKSPACE, Key::Backspace },
  { SDL_SCANCODE_DELETE, Key::Delete },
  { SDL_SCANCODE_INSERT, Key::Insert },
  { SDL_SCANCODE_HOME, Key::Home },
  { SDL_SCANCODE_END, Key::End },
  { SDL_SCANCODE_PAGEUP, Key::PageUp },
  { SDL_SCANCODE_PAGEDOWN, Key::PageDown },
  { SDL_SCANCODE_CAPSLOCK, Key::CapsLock },

  { SDL_SCANCODE_LSHIFT, Key::LeftShift },
  { SDL_SCANCODE_RSHIFT, Key::RightShift },
  { SDL_SCANCODE_LCTRL, Key::LeftCtrl },
  { SDL_SCANCODE_RCTRL, Key::RightCtrl },
  { SDL_SCANCODE_LALT, Key::LeftAlt },
  { SDL_SCANCODE_RALT, Key::RightAlt },
  { SDL_SCANCODE_LGUI, Key::LeftSuper },
  { SDL_SCANCODE_RGUI, Key::RightSuper },

  { SDL_SCANCODE_MINUS, Key::Minus },
  { SDL_SCANCODE_EQUALS, Key::Equals },
  { SDL_SCANCODE_LEFTBRACKET, Key::LeftBracket },
  { SDL_SCANCODE_RIGHTBRACKET, Key::RightBracket },
  { SDL_SCANCODE_BACKSLASH, Key::Backslash },
  { SDL_SCANCODE_SEMICOLON, Key::Semicolon },
  { SDL_SCANCODE_APOSTROPHE, Key::Apostrophe },
  { SDL_SCANCODE_GRAVE, Key::Grave },
  { SDL_SCANCODE_COMMA, Key::Comma },
  { SDL_SCANCODE_PERIOD, Key::Period },
  { SDL_SCANCODE_SLASH, Key::Slash },

  { SDL_SCANCODE_KP_0, Key::Keypad0 },
  { SDL_SCANCODE_KP_1, Key::Keypad1 },
  { SDL_SCANCODE_KP_2, Key::Keypad2 },
  { SDL_SCANCODE_KP_3, Key::Keypad3 },
  { SDL_SCANCODE_KP_4, Key::Keypad4 },
  { SDL_SCANCODE_KP_5, Key::Keypad5 },
  { SDL_SCANCODE_KP_6, Key::Keypad6 },
  { SDL_SCANCODE_KP_7, Key::Keypad7 },
  { SDL_SCANCODE_KP_8, Key::Keypad8 },
  { SDL_SCANCODE_KP_9, Key::Keypad9 },
  { SDL_SCANCODE_KP_PLUS, Key::KeypadPlus },
  { SDL_SCANCODE_KP_MINUS, Key::KeypadMinus },
  { SDL_SCANCODE_KP_MULTIPLY, Key::KeypadMultiply },
  { SDL_SCANCODE_KP_DIVIDE, Key::KeypadDivide },
  { SDL_SCANCODE_KP_PERIOD, Key::KeypadPeriod },
  { SDL_SCANCODE_KP_ENTER, Key::KeypadEnter },
} );

// Every key except Key::Unknown is mapped, so polling can reach any key.
static_assert( KEY_MAPPINGS.size() == KEY_COUNT - 1 );

/// Indexed by SDL_Scancode.
constexpr auto KEYS_BY_SCANCODE = [] {
  auto keys = std::array<Key, SDL_SCANCODE_COUNT>{};
  keys.fill( Key::Unknown );
  for ( const KeyMapping & mapping : KEY_MAPPINGS )
    keys[mapping.scancode] = mapping.key;
  return keys;
}();

/// Indexed by Key; a mapped key's entry is never SDL_SCANCODE_UNKNOWN.
constexpr auto SCANCODES_BY_KEY = [] {
  auto scancodes = std::array<SDL_Scancode, KEY_COUNT>{};
  scancodes.fill( SDL_SCANCODE_UNKNOWN );
  for ( const KeyMapping & mapping : KEY_MAPPINGS )
    scancodes[static_cast<size_t>( mapping.key )] = mapping.scancode;
  return scancodes;
}();

// Every key has its own scancode: none was left out or listed twice.
static_assert( [] {
  for ( size_t i = 1; i < KEY_COUNT; ++i )
    if ( SCANCODES_BY_KEY[i] == SDL_SCANCODE_UNKNOWN ) return false;
  return true;
}() );

struct ButtonMapping {
  int         button;
  MouseButton mouseButton;
};

/// One entry per Skye mouse button; each names its button, so no mapping depends on its position in the list.
constexpr auto BUTTON_MAPPINGS = std::to_array<ButtonMapping>( {
  { SDL_BUTTON_LEFT, MouseButton::Left },
  { SDL_BUTTON_RIGHT, MouseButton::Right },
  { SDL_BUTTON_MIDDLE, MouseButton::Middle },
  { SDL_BUTTON_X1, MouseButton::X1 },
  { SDL_BUTTON_X2, MouseButton::X2 },
} );

static_assert( BUTTON_MAPPINGS.size() == MOUSE_BUTTON_COUNT );

}

Key KeyFromSDLScancode( int scancode ) noexcept {
  if ( scancode < 0 || scancode >= SDL_SCANCODE_COUNT ) return Key::Unknown;

  return KEYS_BY_SCANCODE[static_cast<size_t>( scancode )];
}

int SDLScancodeFromKey( Key key ) noexcept {
  const auto index = static_cast<size_t>( key );
  if ( index >= KEY_COUNT ) return SDL_SCANCODE_UNKNOWN;

  return SCANCODES_BY_KEY[index];
}

std::optional<MouseButton> MouseButtonFromSDL( int button ) noexcept {
  for ( const ButtonMapping & mapping : BUTTON_MAPPINGS )
    if ( mapping.button == button ) return mapping.mouseButton;

  return std::nullopt;
}

int SDLButtonFromMouseButton( MouseButton button ) noexcept {
  for ( const ButtonMapping & mapping : BUTTON_MAPPINGS )
    if ( mapping.mouseButton == button ) return mapping.button;

  return 0;
}

}
