#include "skye/input/ControlNames.hpp"

#include "skye/Util.hpp"

#include <array>
#include <cstddef>
#include <variant>

namespace skye::input {

namespace {

struct ControlText {
  std::string_view name;
  std::string_view displayName;
};

// Indexed by Key. Key::Unknown has no names.
constexpr auto KEY_TEXTS = std::to_array<ControlText>( {
  { "", "" },

  { "a", "A" },
  { "b", "B" },
  { "c", "C" },
  { "d", "D" },
  { "e", "E" },
  { "f", "F" },
  { "g", "G" },
  { "h", "H" },
  { "i", "I" },
  { "j", "J" },
  { "k", "K" },
  { "l", "L" },
  { "m", "M" },
  { "n", "N" },
  { "o", "O" },
  { "p", "P" },
  { "q", "Q" },
  { "r", "R" },
  { "s", "S" },
  { "t", "T" },
  { "u", "U" },
  { "v", "V" },
  { "w", "W" },
  { "x", "X" },
  { "y", "Y" },
  { "z", "Z" },

  { "num0", "0" },
  { "num1", "1" },
  { "num2", "2" },
  { "num3", "3" },
  { "num4", "4" },
  { "num5", "5" },
  { "num6", "6" },
  { "num7", "7" },
  { "num8", "8" },
  { "num9", "9" },

  { "f1", "F1" },
  { "f2", "F2" },
  { "f3", "F3" },
  { "f4", "F4" },
  { "f5", "F5" },
  { "f6", "F6" },
  { "f7", "F7" },
  { "f8", "F8" },
  { "f9", "F9" },
  { "f10", "F10" },
  { "f11", "F11" },
  { "f12", "F12" },

  { "up", "Up Arrow" },
  { "down", "Down Arrow" },
  { "left", "Left Arrow" },
  { "right", "Right Arrow" },

  { "space", "Space" },
  { "enter", "Enter" },
  { "escape", "Escape" },
  { "tab", "Tab" },
  { "backspace", "Backspace" },
  { "delete", "Delete" },
  { "insert", "Insert" },
  { "home", "Home" },
  { "end", "End" },
  { "page_up", "Page Up" },
  { "page_down", "Page Down" },
  { "caps_lock", "Caps Lock" },

  { "left_shift", "Left Shift" },
  { "right_shift", "Right Shift" },
  { "left_ctrl", "Left Ctrl" },
  { "right_ctrl", "Right Ctrl" },
  { "left_alt", "Left Alt" },
  { "right_alt", "Right Alt" },
  { "left_super", "Left Super" },
  { "right_super", "Right Super" },

  { "minus", "-" },
  { "equals", "=" },
  { "left_bracket", "[" },
  { "right_bracket", "]" },
  { "backslash", "\\" },
  { "semicolon", ";" },
  { "apostrophe", "'" },
  { "grave", "`" },
  { "comma", "," },
  { "period", "." },
  { "slash", "/" },

  { "keypad_0", "Keypad 0" },
  { "keypad_1", "Keypad 1" },
  { "keypad_2", "Keypad 2" },
  { "keypad_3", "Keypad 3" },
  { "keypad_4", "Keypad 4" },
  { "keypad_5", "Keypad 5" },
  { "keypad_6", "Keypad 6" },
  { "keypad_7", "Keypad 7" },
  { "keypad_8", "Keypad 8" },
  { "keypad_9", "Keypad 9" },
  { "keypad_plus", "Keypad +" },
  { "keypad_minus", "Keypad -" },
  { "keypad_multiply", "Keypad *" },
  { "keypad_divide", "Keypad /" },
  { "keypad_period", "Keypad ." },
  { "keypad_enter", "Keypad Enter" },
} );

// Indexed by MouseButton.
constexpr auto MOUSE_BUTTON_TEXTS = std::to_array<ControlText>( {
  { "mouse_left", "Left Mouse Button" },
  { "mouse_right", "Right Mouse Button" },
  { "mouse_middle", "Middle Mouse Button" },
  { "mouse_x1", "Mouse Button 4" },
  { "mouse_x2", "Mouse Button 5" },
} );

static_assert( KEY_TEXTS.size() == KEY_COUNT, "Every Key needs names" );
static_assert( MOUSE_BUTTON_TEXTS.size() == MOUSE_BUTTON_COUNT, "Every MouseButton needs names" );

// Returns the control's names. Fails if it is Key::Unknown or out of range.
[[nodiscard]] const ControlText & TextOf( Control control ) {
  if ( const Key * key = std::get_if<Key>( &control ) ) {
    const auto index = static_cast<size_t>( *key );
    if ( *key == Key::Unknown || index >= KEY_COUNT )
      util::Fail( "Key {} has no name.", index );
    return KEY_TEXTS[index];
  }

  const auto index = static_cast<size_t>( std::get<MouseButton>( control ) );
  if ( index >= MOUSE_BUTTON_COUNT )
    util::Fail( "Mouse button {} has no name.", index );
  return MOUSE_BUTTON_TEXTS[index];
}

}

std::string_view ControlName( Control control ) {
  return TextOf( control ).name;
}

std::string_view ControlDisplayName( Control control ) {
  return TextOf( control ).displayName;
}

std::optional<Control> FindControl( std::string_view name ) noexcept {
  if ( name.empty() ) return std::nullopt;

  for ( size_t key = 0; key < KEY_COUNT; ++key )
    if ( KEY_TEXTS[key].name == name ) return Control{ static_cast<Key>( key ) };

  for ( size_t button = 0; button < MOUSE_BUTTON_COUNT; ++button )
    if ( MOUSE_BUTTON_TEXTS[button].name == name ) return Control{ static_cast<MouseButton>( button ) };

  return std::nullopt;
}

}
