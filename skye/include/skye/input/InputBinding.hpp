#pragma once

#include "skye/input/InputCodes.hpp"
#include "skye/input/InputEvent.hpp"

namespace skye::input {

/// A control bound to an action: the action fires when the control is pressed (Pressed) or released (Released).
struct ActionBinding {
  Control control{ Key::Unknown };
  Trigger trigger{ Trigger::Pressed };

  /// Compares every field.
  friend bool operator==( const ActionBinding &, const ActionBinding & ) = default;
};

/// A control bound to a state, and the value it adds to the state while held.
struct StateBinding {
  Control control{ Key::Unknown };
  float   value{ 0.0f };

  /// Compares every field.
  friend bool operator==( const StateBinding &, const StateBinding & ) = default;
};

}
