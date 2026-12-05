#pragma once

#include "skye/input/InputCodes.hpp"

#include <optional>
#include <string_view>

namespace skye::input {

/// @file
/// Every key and mouse button has two names, kept in cold tables apart from everything input handling uses:
/// - A stable name, which saved controls use: lower-case letters, digits and `_`, the same on every platform and
///   never translated. Keys are named after the US layout (`a`, `num1`, `space`, `left_shift`, `keypad_enter`), mouse
///   buttons start with `mouse_` (`mouse_left`, `mouse_x1`), and no key's name does, so every name is unambiguous.
/// - A display name, what a controls menu shows: "A", "1", "Space", "Left Shift", "Left Mouse Button".
/// Key::Unknown, Key::Count and values out of range have neither.

/// Returns the control's stable name. Fails if it is Key::Unknown or out of range.
[[nodiscard]] std::string_view ControlName( Control control );

/// Returns the control's display name, for menus. Fails if it is Key::Unknown or out of range.
[[nodiscard]] std::string_view ControlDisplayName( Control control );

/// Returns the control with the stable name, or nothing if none has it. Searches every name, so it is meant for loading
/// controls, not for code that runs every frame.
[[nodiscard]] std::optional<Control> FindControl( std::string_view name ) noexcept;

}
