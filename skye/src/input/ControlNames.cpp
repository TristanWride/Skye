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

struct KeyText {
  Key              key;
  std::string_view name;
  std::string_view displayName;
};

struct MouseButtonText {
  MouseButton      button;
  std::string_view name;
  std::string_view displayName;
};

/// The names of every key but Key::Unknown, which has none. Each entry names its key, so no name depends on where it sits
/// in the list, only on the Key it is written beside.
constexpr auto KEY_TEXT_LIST = std::to_array<KeyText>( {
  { Key::A, "a", "A" },
  { Key::B, "b", "B" },
  { Key::C, "c", "C" },
  { Key::D, "d", "D" },
  { Key::E, "e", "E" },
  { Key::F, "f", "F" },
  { Key::G, "g", "G" },
  { Key::H, "h", "H" },
  { Key::I, "i", "I" },
  { Key::J, "j", "J" },
  { Key::K, "k", "K" },
  { Key::L, "l", "L" },
  { Key::M, "m", "M" },
  { Key::N, "n", "N" },
  { Key::O, "o", "O" },
  { Key::P, "p", "P" },
  { Key::Q, "q", "Q" },
  { Key::R, "r", "R" },
  { Key::S, "s", "S" },
  { Key::T, "t", "T" },
  { Key::U, "u", "U" },
  { Key::V, "v", "V" },
  { Key::W, "w", "W" },
  { Key::X, "x", "X" },
  { Key::Y, "y", "Y" },
  { Key::Z, "z", "Z" },

  { Key::Num0, "num0", "0" },
  { Key::Num1, "num1", "1" },
  { Key::Num2, "num2", "2" },
  { Key::Num3, "num3", "3" },
  { Key::Num4, "num4", "4" },
  { Key::Num5, "num5", "5" },
  { Key::Num6, "num6", "6" },
  { Key::Num7, "num7", "7" },
  { Key::Num8, "num8", "8" },
  { Key::Num9, "num9", "9" },

  { Key::F1, "f1", "F1" },
  { Key::F2, "f2", "F2" },
  { Key::F3, "f3", "F3" },
  { Key::F4, "f4", "F4" },
  { Key::F5, "f5", "F5" },
  { Key::F6, "f6", "F6" },
  { Key::F7, "f7", "F7" },
  { Key::F8, "f8", "F8" },
  { Key::F9, "f9", "F9" },
  { Key::F10, "f10", "F10" },
  { Key::F11, "f11", "F11" },
  { Key::F12, "f12", "F12" },

  { Key::Up, "up", "Up Arrow" },
  { Key::Down, "down", "Down Arrow" },
  { Key::Left, "left", "Left Arrow" },
  { Key::Right, "right", "Right Arrow" },

  { Key::Space, "space", "Space" },
  { Key::Enter, "enter", "Enter" },
  { Key::Escape, "escape", "Escape" },
  { Key::Tab, "tab", "Tab" },
  { Key::Backspace, "backspace", "Backspace" },
  { Key::Delete, "delete", "Delete" },
  { Key::Insert, "insert", "Insert" },
  { Key::Home, "home", "Home" },
  { Key::End, "end", "End" },
  { Key::PageUp, "page_up", "Page Up" },
  { Key::PageDown, "page_down", "Page Down" },
  { Key::CapsLock, "caps_lock", "Caps Lock" },

  { Key::LeftShift, "left_shift", "Left Shift" },
  { Key::RightShift, "right_shift", "Right Shift" },
  { Key::LeftCtrl, "left_ctrl", "Left Ctrl" },
  { Key::RightCtrl, "right_ctrl", "Right Ctrl" },
  { Key::LeftAlt, "left_alt", "Left Alt" },
  { Key::RightAlt, "right_alt", "Right Alt" },
  { Key::LeftSuper, "left_super", "Left Super" },
  { Key::RightSuper, "right_super", "Right Super" },

  { Key::Minus, "minus", "-" },
  { Key::Equals, "equals", "=" },
  { Key::LeftBracket, "left_bracket", "[" },
  { Key::RightBracket, "right_bracket", "]" },
  { Key::Backslash, "backslash", "\\" },
  { Key::Semicolon, "semicolon", ";" },
  { Key::Apostrophe, "apostrophe", "'" },
  { Key::Grave, "grave", "`" },
  { Key::Comma, "comma", "," },
  { Key::Period, "period", "." },
  { Key::Slash, "slash", "/" },

  { Key::Keypad0, "keypad_0", "Keypad 0" },
  { Key::Keypad1, "keypad_1", "Keypad 1" },
  { Key::Keypad2, "keypad_2", "Keypad 2" },
  { Key::Keypad3, "keypad_3", "Keypad 3" },
  { Key::Keypad4, "keypad_4", "Keypad 4" },
  { Key::Keypad5, "keypad_5", "Keypad 5" },
  { Key::Keypad6, "keypad_6", "Keypad 6" },
  { Key::Keypad7, "keypad_7", "Keypad 7" },
  { Key::Keypad8, "keypad_8", "Keypad 8" },
  { Key::Keypad9, "keypad_9", "Keypad 9" },
  { Key::KeypadPlus, "keypad_plus", "Keypad +" },
  { Key::KeypadMinus, "keypad_minus", "Keypad -" },
  { Key::KeypadMultiply, "keypad_multiply", "Keypad *" },
  { Key::KeypadDivide, "keypad_divide", "Keypad /" },
  { Key::KeypadPeriod, "keypad_period", "Keypad ." },
  { Key::KeypadEnter, "keypad_enter", "Keypad Enter" },
} );

/// Indexed by Key; Key::Unknown has empty names.
constexpr auto KEY_TEXTS = [] {
  auto texts = std::array<ControlText, KEY_COUNT>{};
  for ( const KeyText & entry : KEY_TEXT_LIST )
    texts[static_cast<size_t>( entry.key )] = ControlText{ .name = entry.name, .displayName = entry.displayName };
  return texts;
}();

/// The names of every mouse button, each naming its button.
constexpr auto MOUSE_BUTTON_TEXT_LIST = std::to_array<MouseButtonText>( {
  { MouseButton::Left, "mouse_left", "Left Mouse Button" },
  { MouseButton::Right, "mouse_right", "Right Mouse Button" },
  { MouseButton::Middle, "mouse_middle", "Middle Mouse Button" },
  { MouseButton::X1, "mouse_x1", "Mouse Button 4" },
  { MouseButton::X2, "mouse_x2", "Mouse Button 5" },
} );

/// Indexed by MouseButton.
constexpr auto MOUSE_BUTTON_TEXTS = [] {
  auto texts = std::array<ControlText, MOUSE_BUTTON_COUNT>{};
  for ( const MouseButtonText & entry : MOUSE_BUTTON_TEXT_LIST )
    texts[static_cast<size_t>( entry.button )] = ControlText{ .name = entry.name, .displayName = entry.displayName };
  return texts;
}();

// Every key but Key::Unknown and every button is listed once, and no name is shared, so every control has its own name.
static_assert( KEY_TEXT_LIST.size() == KEY_COUNT - 1, "Every Key needs names" );
static_assert( MOUSE_BUTTON_TEXT_LIST.size() == MOUSE_BUTTON_COUNT, "Every MouseButton needs names" );
static_assert( [] {
  auto seen = std::array<bool, KEY_COUNT>{};
  for ( const KeyText & entry : KEY_TEXT_LIST ) {
    if ( entry.key == Key::Unknown || seen[static_cast<size_t>( entry.key )] || entry.name.empty() ) return false;
    seen[static_cast<size_t>( entry.key )] = true;
  }
  auto buttons = std::array<bool, MOUSE_BUTTON_COUNT>{};
  for ( const MouseButtonText & entry : MOUSE_BUTTON_TEXT_LIST ) {
    if ( buttons[static_cast<size_t>( entry.button )] || entry.name.empty() ) return false;
    buttons[static_cast<size_t>( entry.button )] = true;
  }
  return true;
}(),
               "A control is listed twice or has no name" );

/// Returns the control's names. Fails if it is Key::Unknown or out of range.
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
