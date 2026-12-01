#pragma once

#include "skye/WindowID.hpp"
#include "skye/input/InputCodes.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>

namespace skye::testing {

/// Which PlatformEventHandler callback a PlatformInput stands for.
enum class PlatformInputType : uint8_t {
  Key,
  MouseButton,
  MouseMotion,
  MouseWheel,
  Text,
  Quit,
  WindowCloseRequested,
  WindowResized,
  WindowFocus,
  Unhandled ///< A platform event with no callback: handled, but invokes nothing.
};

/// One platform event as test code describes it: handled by MockInputService and recorded by RecordingEventHandler.
/// Only test code keeps events like this; services and InputSystem never do.
struct PlatformInput {
  PlatformInputType        type{ PlatformInputType::Unhandled };
  input::Key               key{ input::Key::Unknown };         ///< For Key.
  input::MouseButton       button{ input::MouseButton::Left }; ///< For MouseButton.
  bool                     down{ false };                      ///< Pressed for Key and MouseButton, focused for WindowFocus.
  std::array<float, 2>     position{};                         ///< For MouseButton and MouseMotion.
  std::array<float, 2>     vector{};                           ///< The motion, the scrolling or the size.
  std::string              text;                               ///< For Text.
  WindowID                 window{ NO_WINDOW };                ///< For every type but Quit and Unhandled; 0 for none.
  std::chrono::nanoseconds timestamp{ std::chrono::nanoseconds::zero() };

  /// Compares every field.
  [[nodiscard]] friend bool operator==( const PlatformInput &, const PlatformInput & ) = default;
};

}
