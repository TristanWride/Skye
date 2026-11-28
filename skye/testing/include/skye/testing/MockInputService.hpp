#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"

#include <cstdint>
#include <string_view>

namespace skye::testing {

// InputService driven by test code instead of a device. Calls like Press() record raw input exactly as a platform
// service would, and InputSystem::Update() picks it up through TakeFrame(). Press() on a key that is already down is
// recorded too, so tests can check that InputSystem ignores repeated presses.
class MockInputService final : public input::InputService {
private:
  input::InputFrame pending_;
  Vec2              mousePosition_;
  input::CursorMode cursorMode_{ input::CursorMode::Normal };
  bool              textInputActive_{ false };
  uint64_t          framesTaken_{ 0 };

public:
  // Starts with no pending input, the mouse at ( 0, 0 ), a normal cursor and text input off.
  explicit MockInputService() = default;

  MockInputService( const MockInputService & )             = delete;
  MockInputService & operator=( const MockInputService & ) = delete;

  // Records a key press.
  void Press( input::Key key, uint64_t timestamp = 0 );

  // Records a key release.
  void Release( input::Key key, uint64_t timestamp = 0 );

  // Records a mouse button press.
  void PressButton( input::MouseButton button, uint64_t timestamp = 0 );

  // Records a mouse button release.
  void ReleaseButton( input::MouseButton button, uint64_t timestamp = 0 );

  // Moves the mouse by delta, adding to both its position and the frame's mouse delta.
  void MoveMouse( Vec2 delta );

  // Puts the mouse at position without adding any motion, as a warp would.
  void SetMousePosition( Vec2 position );

  // Records wheel scrolling.
  void Scroll( Vec2 delta );

  // Records typed UTF-8 text, whether or not text input is active: tests decide what the user typed.
  void TypeText( std::string_view text );

  // Returns how many times TakeFrame() has been called.
  [[nodiscard]] uint64_t FramesTaken() const noexcept;

  // Hands the pending input over and starts a new frame.
  void TakeFrame( input::InputFrame & out ) override;

  // Returns the position set by MoveMouse() and SetMousePosition().
  [[nodiscard]] Vec2 MousePosition() const override;

  // Records the requested mode.
  void SetCursorMode( input::CursorMode mode ) override;

  // Returns the mode last requested.
  [[nodiscard]] input::CursorMode CurrentCursorMode() const override;

  // Records that text input was started.
  void StartTextInput() override;

  // Records that text input was stopped.
  void StopTextInput() override;

  // Returns whether text input was last started rather than stopped.
  [[nodiscard]] bool IsTextInputActive() const override;

private:
  // Appends one raw event.
  void Record( input::RawInputType type, input::Key key, input::MouseButton button, uint64_t timestamp );
};

}
