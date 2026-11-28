#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace skye::input {

enum class RawInputType : uint8_t {
  KeyDown,
  KeyUp,
  MouseButtonDown,
  MouseButtonUp
};

// One key or mouse button transition, in Skye codes. Key repeats are not reported.
struct RawInputEvent {
  RawInputType type      = RawInputType::KeyDown;
  Key          key       = Key::Unknown;      // For KeyDown and KeyUp.
  MouseButton  button    = MouseButton::Left; // For MouseButtonDown and MouseButtonUp.
  uint64_t     timestamp = 0;                 // In the service's units.
};

// Everything a service gathered between two InputService::TakeFrame() calls.
struct InputFrame {
  std::vector<RawInputEvent> events;     // In the order they happened.
  Vec2                       mouseDelta; // Total mouse motion.
  Vec2                       wheelDelta; // Total wheel scrolling: x right, y away from the user.
  std::string                text;       // UTF-8 text typed while text input was active.

  // Empties the frame, keeping its capacity.
  void Clear() noexcept {
    events.clear();
    mouseDelta = Vec2{};
    wheelDelta = Vec2{};
    text.clear();
  }
};

// Device layer under InputSystem: gathers raw input from a platform between frames.
class InputService {
public:
  virtual ~InputService() = default;

  // Moves the input gathered since the last call into out, which is cleared first, and starts gathering afresh.
  // Implementations swap buffers with out, so neither side allocates once their capacities have grown.
  virtual void TakeFrame( InputFrame & out ) = 0;

  // Returns the mouse position in window coordinates, as of the latest gathered input.
  [[nodiscard]] virtual Vec2 MousePosition() const = 0;

  // Changes how the cursor behaves over the window.
  virtual void SetCursorMode( CursorMode mode ) = 0;

  // Returns the mode last set with SetCursorMode() (Normal at first).
  [[nodiscard]] virtual CursorMode CurrentCursorMode() const = 0;

  // Starts reporting typed text in InputFrame::text.
  virtual void StartTextInput() = 0;

  // Stops reporting typed text.
  virtual void StopTextInput() = 0;

  // Returns whether typed text is being reported.
  [[nodiscard]] virtual bool IsTextInputActive() const = 0;
};

}
