#pragma once

#include <cstddef>
#include <cstdint>
#include <variant>

namespace skye::input {

/// Physical keys, named after the US layout. Services translate their device codes to these.
enum class Key : uint16_t {
  Unknown,

  A,
  B,
  C,
  D,
  E,
  F,
  G,
  H,
  I,
  J,
  K,
  L,
  M,
  N,
  O,
  P,
  Q,
  R,
  S,
  T,
  U,
  V,
  W,
  X,
  Y,
  Z,

  Num0,
  Num1,
  Num2,
  Num3,
  Num4,
  Num5,
  Num6,
  Num7,
  Num8,
  Num9,

  F1,
  F2,
  F3,
  F4,
  F5,
  F6,
  F7,
  F8,
  F9,
  F10,
  F11,
  F12,

  Up,
  Down,
  Left,
  Right,

  Space,
  Enter,
  Escape,
  Tab,
  Backspace,
  Delete,
  Insert,
  Home,
  End,
  PageUp,
  PageDown,
  CapsLock,

  LeftShift,
  RightShift,
  LeftCtrl,
  RightCtrl,
  LeftAlt,
  RightAlt,
  LeftSuper,
  RightSuper,

  Minus,
  Equals,
  LeftBracket,
  RightBracket,
  Backslash,
  Semicolon,
  Apostrophe,
  Grave,
  Comma,
  Period,
  Slash,

  Keypad0,
  Keypad1,
  Keypad2,
  Keypad3,
  Keypad4,
  Keypad5,
  Keypad6,
  Keypad7,
  Keypad8,
  Keypad9,
  KeypadPlus,
  KeypadMinus,
  KeypadMultiply,
  KeypadDivide,
  KeypadPeriod,
  KeypadEnter,

  Count ///< Not a key: the number of Key values.
};

/// Mouse buttons, in the order platform services number them.
enum class MouseButton : uint8_t {
  Left,
  Right,
  Middle,
  X1,
  X2,

  Count ///< Not a button: the number of MouseButton values.
};

/// How the mouse cursor behaves over the application's window.
enum class CursorMode : uint8_t {
  Normal,   ///< Visible and free to move.
  Hidden,   ///< Invisible over the window, but still moves and reports its position.
  Relative, ///< Invisible and confined to the window; only motion deltas are meaningful.
};

/// Number of Key values, Key::Unknown included.
inline constexpr size_t KEY_COUNT = static_cast<size_t>( Key::Count );

/// Number of MouseButton values.
inline constexpr size_t MOUSE_BUTTON_COUNT = static_cast<size_t>( MouseButton::Count );

/// Something a player presses that actions and states can be bound to: a key or a mouse button. A Key or MouseButton
/// converts to it implicitly. Ordered keys first, then mouse buttons.
using Control = std::variant<Key, MouseButton>;

}
