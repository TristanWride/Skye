#pragma once

#include "skye/input/InputBinding.hpp"
#include "skye/input/InputCodes.hpp"

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skye::input {

/// @file
/// How saved controls spell an input's bindings: a list separated by ", ", each a control's stable name (see
/// ControlName()) and what it does. An action's binding is the control alone for its press, or the control and
/// ":released" for its release (":pressed" is read too); a state's is the control, ':' and the value it adds, in the
/// shortest form that reads back exactly. An empty list means unbound:
///
/// ```
/// mouse_left, f
/// left_ctrl, left_ctrl:released
/// d:1, a:-1, right:0.5
/// ```
///
/// Control names have no ',' or ':', and the text never starts or ends with a space, so it is always a valid INI value.

/// What a saved binding does with its control.
enum class SavedBindingKind : uint8_t {
  Press,   ///< Fires an action when pressed.
  Release, ///< Fires an action when released.
  Value,   ///< Adds its value to a state while held.
};

/// One binding as saved controls spell it, read before it is known whether its input is an action or a state.
struct SavedBinding {
  Control          control{ Key::Unknown };
  SavedBindingKind kind{ SavedBindingKind::Press };
  float            value{ 0.0f }; ///< For Value.

  /// Compares every field.
  friend bool operator==( const SavedBinding &, const SavedBinding & ) = default;
};

/// Reads a list of saved bindings, or returns why the text is not one: an empty binding, an unknown control, or
/// something after a ':' that is neither a trigger nor a finite number. Spaces and tabs around each binding are
/// ignored. Never depends on the locale.
[[nodiscard]] std::expected<std::vector<SavedBinding>, std::string> ParseSavedBindings( std::string_view text );

/// Writes a list of saved bindings. Fails if a control is Key::Unknown or out of range.
[[nodiscard]] std::string FormatSavedBindings( std::span<const SavedBinding> bindings );

/// Returns an action's bindings as saved bindings.
[[nodiscard]] std::vector<SavedBinding> ToSavedBindings( std::span<const ActionBinding> bindings );

/// Returns a state's bindings as saved bindings.
[[nodiscard]] std::vector<SavedBinding> ToSavedBindings( std::span<const StateBinding> bindings );

}
