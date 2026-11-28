#pragma once

#include "skye/Vec2.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/PlatformEventHandler.hpp"
#include "skye/testing/PlatformInput.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string_view>

namespace skye::testing {

// InputService driven by test code instead of a platform. Calls like Press() queue a platform event, standing in for
// the platform's own queue, and each PollEvent() takes the oldest and invokes the handler's callback for it, as a
// platform service would. Press() on a key that is already down is queued too, so tests can check that InputSystem
// ignores repeated presses.
// Device state changes as each event is taken, before its callback runs, as a platform's would: a key is held once its
// Press() has been polled, and the mouse is where the latest polled motion put it. Held state is tracked for every key
// and button, but IsDown() only answers for those registered with TrackForPolling(), as the InputService contract
// requires.
class MockInputService final : public input::InputService {
private:
  std::deque<PlatformInput> queue_;
  Vec2                      mousePosition_;       // As of the latest event taken.
  Vec2                      queuedMousePosition_; // As of the latest event queued.
  input::CursorMode         cursorMode_{ input::CursorMode::Normal };
  bool                      textInputActive_{ false };
  uint64_t                  eventsTaken_{ 0 };
  uint64_t                  now_{ 0 };

  std::array<bool, input::KEY_COUNT>          keysDown_{};
  std::array<bool, input::MOUSE_BUTTON_COUNT> buttonsDown_{};
  std::array<bool, input::KEY_COUNT>          keysTracked_{};
  std::array<bool, input::MOUSE_BUTTON_COUNT> buttonsTracked_{};

public:
  // Starts with no queued events, the mouse at ( 0, 0 ), a normal cursor and text input off.
  explicit MockInputService() = default;

  MockInputService( const MockInputService & )             = delete;
  MockInputService & operator=( const MockInputService & ) = delete;

  // Queues a key press, which holds the key once taken.
  void Press( input::Key key, uint64_t timestamp = 0 );

  // Queues a key release, which lets go of the key once taken.
  void Release( input::Key key, uint64_t timestamp = 0 );

  // Queues a mouse button press at the mouse's queued position, which holds the button once taken.
  void PressButton( input::MouseButton button, uint64_t timestamp = 0 );

  // Queues a mouse button release at the mouse's queued position, which lets go of the button once taken.
  void ReleaseButton( input::MouseButton button, uint64_t timestamp = 0 );

  // Queues mouse motion by delta from the mouse's queued position, which moves the mouse once taken.
  void MoveMouse( Vec2 delta, uint64_t timestamp = 0 );

  // Puts the mouse at position at once, without queuing any motion, as a warp would.
  void SetMousePosition( Vec2 position );

  // Queues wheel scrolling.
  void Scroll( Vec2 delta, uint64_t timestamp = 0 );

  // Queues typed UTF-8 text, whether or not text input is active: tests decide what the user typed.
  void TypeText( std::string_view text, uint64_t timestamp = 0 );

  // Queues a request to quit.
  void RequestQuit( uint64_t timestamp = 0 );

  // Queues a window resize to size.
  void ResizeWindow( Vec2 size, uint64_t timestamp = 0 );

  // Queues the window gaining or losing focus.
  void FocusWindow( bool focused, uint64_t timestamp = 0 );

  // Queues any event as is, including ones with invalid codes or no callback (PlatformInputType::Unhandled). Device
  // state changes for valid keys and buttons only, and the mouse moves to a MouseMotion's position.
  void Queue( PlatformInput event );

  // Returns how many queued events have not been taken yet.
  [[nodiscard]] size_t PendingEvents() const noexcept;

  // Returns how many events PollEvent() has taken.
  [[nodiscard]] uint64_t EventsTaken() const noexcept;

  // Sets the time Now() returns (0 at first).
  void SetTime( uint64_t now ) noexcept;

  // Returns whether the key was registered with TrackForPolling().
  [[nodiscard]] bool IsTracked( input::Key key ) const;

  // Returns whether the button was registered with TrackForPolling().
  [[nodiscard]] bool IsTracked( input::MouseButton button ) const;

  // Takes the oldest queued event, updates device state from it and invokes the handler's callback for it. Returns
  // false if the queue is empty.
  bool PollEvent( input::PlatformEventHandler & handler ) override;

  // Returns the time from SetTime().
  [[nodiscard]] uint64_t Now() const override;

  // Registers the key for IsDown(). Fails if the key is Unknown or out of range.
  void TrackForPolling( input::Key key ) override;

  // Registers the button for IsDown(). Fails if the button is out of range.
  void TrackForPolling( input::MouseButton button ) override;

  // Returns whether the key is held, from the presses and releases taken so far. Fails if the key is not registered.
  [[nodiscard]] bool IsDown( input::Key key ) const override;

  // Returns whether the button is held, from the presses and releases taken so far. Fails if the button is not
  // registered.
  [[nodiscard]] bool IsDown( input::MouseButton button ) const override;

  // Returns the position from the motion taken so far and SetMousePosition().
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

  // Updates device state as the event is taken.
  void Apply( const PlatformInput & event );
};

}
