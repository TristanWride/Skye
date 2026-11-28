#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace skye::testing {

// InputService driven by test code instead of a device. Calls like Press() record raw input exactly as a platform
// service would, and InputSystem::Update() picks it up through TakeFrame(). Press() on a key that is already down is
// recorded too, so tests can check that InputSystem ignores repeated presses.
// Held state is tracked internally from Press() and Release() (a mock has no device to read), for every key and
// button, but IsDown() only answers for those registered with TrackForPolling(), as the InputService contract requires.
class MockInputService final : public input::InputService {
private:
  input::InputFrame pending_;
  Vec2              mousePosition_;
  input::CursorMode cursorMode_{ input::CursorMode::Normal };
  bool              textInputActive_{ false };
  uint64_t          framesTaken_{ 0 };
  uint64_t          now_{ 0 };

  std::array<bool, input::KEY_COUNT>          keysDown_{};
  std::array<bool, input::MOUSE_BUTTON_COUNT> buttonsDown_{};
  std::array<bool, input::KEY_COUNT>          keysTracked_{};
  std::array<bool, input::MOUSE_BUTTON_COUNT> buttonsTracked_{};

public:
  // Starts with no pending input, the mouse at ( 0, 0 ), a normal cursor and text input off.
  explicit MockInputService() = default;

  MockInputService( const MockInputService & )             = delete;
  MockInputService & operator=( const MockInputService & ) = delete;

  // Records a key press and marks the key held.
  void Press( input::Key key, uint64_t timestamp = 0 );

  // Records a key release and marks the key up.
  void Release( input::Key key, uint64_t timestamp = 0 );

  // Records a mouse button press and marks the button held.
  void PressButton( input::MouseButton button, uint64_t timestamp = 0 );

  // Records a mouse button release and marks the button up.
  void ReleaseButton( input::MouseButton button, uint64_t timestamp = 0 );

  // Moves the mouse by delta, adding to both its position and the frame's mouse delta.
  void MoveMouse( Vec2 delta );

  // Puts the mouse at position without adding any motion, as a warp would.
  void SetMousePosition( Vec2 position );

  // Records wheel scrolling.
  void Scroll( Vec2 delta );

  // Records typed UTF-8 text, whether or not text input is active: tests decide what the user typed.
  void TypeText( std::string_view text );

  // Sets the timestamp TakeFrame() gives later frames (0 at first).
  void SetTime( uint64_t now ) noexcept;

  // Returns how many times TakeFrame() has been called.
  [[nodiscard]] uint64_t FramesTaken() const noexcept;

  // Returns whether the key was registered with TrackForPolling().
  [[nodiscard]] bool IsTracked( input::Key key ) const;

  // Returns whether the button was registered with TrackForPolling().
  [[nodiscard]] bool IsTracked( input::MouseButton button ) const;

  // Hands the pending input over, stamped with the time from SetTime(), and starts a new frame.
  void TakeFrame( input::InputFrame & out ) override;

  // Registers the key for IsDown(). Fails if the key is Unknown or out of range.
  void TrackForPolling( input::Key key ) override;

  // Registers the button for IsDown(). Fails if the button is out of range.
  void TrackForPolling( input::MouseButton button ) override;

  // Returns whether the key is held, from Press() and Release(). Fails if the key is not registered.
  [[nodiscard]] bool IsDown( input::Key key ) const override;

  // Returns whether the button is held, from PressButton() and ReleaseButton(). Fails if the button is not registered.
  [[nodiscard]] bool IsDown( input::MouseButton button ) const override;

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
  // Returns the key's index. Fails if the key is Unknown or out of range.
  [[nodiscard]] static size_t IndexOf( input::Key key );

  // Returns the button's index. Fails if the button is out of range.
  [[nodiscard]] static size_t IndexOf( input::MouseButton button );

  // Appends one raw event.
  void Record( input::RawInputType type, input::Key key, input::MouseButton button, uint64_t timestamp );
};

}
