#pragma once

#include "skye/WindowID.hpp"
#include "skye/input/InputCodes.hpp"
#include "skye/input/InputService.hpp"
#include "skye/input/PlatformEventHandler.hpp"
#include "skye/testing/PlatformInput.hpp"
#include "skye/window/WindowManager.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <string_view>
#include <unordered_map>

namespace skye::testing {

/// InputService driven by test code instead of a platform. Events are pushed as a platform layer would push them:
/// HandleEvent() takes one PlatformInput and invokes the handler's callback for it before returning, and helpers like
/// Press() build the PlatformInput and handle it at once. Nothing is queued. Press() on a key that is already down is
/// handled too, so tests can check that InputSystem ignores repeated presses.
/// Device state changes as each event is handled, before its callback runs, as a platform's would: a key is held from
/// its Press() on, and the mouse is where the latest motion put it. Held state is tracked for every key and button, but
/// IsDown() only answers for those registered with TrackForPolling(), as the InputService contract requires.
/// Events carry whatever window the test gives them (0 by default), whether or not it is open. Cursor mode and text
/// input are recorded per window and fail for a window the window manager does not have open.
class MockInputService final : public input::InputService {
private:
  /// A window's recorded cursor mode and text input.
  struct WindowState {
    input::CursorMode cursorMode{ input::CursorMode::Normal };
    bool              textInputActive{ false };
  };

private:
  window::WindowManager &                   windows_;
  std::unordered_map<WindowID, WindowState> windowStates_; ///< Windows without an entry have the defaults.
  std::array<float, 2>                      mousePosition_{};
  WindowID                                  mouseFocusWindow_{ NO_WINDOW };

  std::array<bool, input::KEY_COUNT>          keysDown_{};
  std::array<bool, input::MOUSE_BUTTON_COUNT> buttonsDown_{};
  std::array<bool, input::KEY_COUNT>          keysTracked_{};
  std::array<bool, input::MOUSE_BUTTON_COUNT> buttonsTracked_{};

public:
  /// Borrows the window manager, which must outlive the service and is only asked which windows are open. Starts with
  /// the mouse at ( 0, 0 ) over no window, and every window with a normal cursor and text input off.
  explicit MockInputService( window::WindowManager & windows );

  MockInputService( const MockInputService & )             = delete;
  MockInputService & operator=( const MockInputService & ) = delete;

  /// Updates device state from the event, then invokes the handler's callback for it, if any, before returning. Any
  /// event is handled as is, including ones with invalid codes or no callback (PlatformInputType::Unhandled). Device
  /// state changes for valid keys and buttons only, and the mouse moves to a MouseMotion's position.
  void HandleEvent( const PlatformInput & event, input::PlatformEventHandler & handler );

  /// Handles a key press, which holds the key.
  void Press( input::PlatformEventHandler & handler, input::Key key, std::chrono::nanoseconds timestamp = {}, WindowID window = NO_WINDOW );

  /// Handles a key release, which lets go of the key.
  void Release( input::PlatformEventHandler & handler, input::Key key, std::chrono::nanoseconds timestamp = {}, WindowID window = NO_WINDOW );

  /// Handles a mouse button press at the mouse's position, which holds the button.
  void PressButton( input::PlatformEventHandler & handler, input::MouseButton button, std::chrono::nanoseconds timestamp = {}, WindowID window = NO_WINDOW );

  /// Handles a mouse button release at the mouse's position, which lets go of the button.
  void ReleaseButton( input::PlatformEventHandler & handler, input::MouseButton button, std::chrono::nanoseconds timestamp = {}, WindowID window = NO_WINDOW );

  /// Handles mouse motion by delta from the mouse's position, which moves the mouse.
  void MoveMouse( input::PlatformEventHandler & handler, std::array<float, 2> delta, std::chrono::nanoseconds timestamp = {}, WindowID window = NO_WINDOW );

  /// Handles wheel scrolling.
  void Scroll( input::PlatformEventHandler & handler, std::array<float, 2> delta, std::chrono::nanoseconds timestamp = {}, WindowID window = NO_WINDOW );

  /// Handles typed UTF-8 text, whether or not text input is active: tests decide what the user typed.
  void TypeText( input::PlatformEventHandler & handler, std::string_view text, std::chrono::nanoseconds timestamp = {}, WindowID window = NO_WINDOW );

  /// Handles a request to quit.
  void RequestQuit( input::PlatformEventHandler & handler, std::chrono::nanoseconds timestamp = {} );

  /// Handles a request to close the window.
  void RequestWindowClose( input::PlatformEventHandler & handler, WindowID window, std::chrono::nanoseconds timestamp = {} );

  /// Handles a window resize to size.
  void ResizeWindow( input::PlatformEventHandler & handler, std::array<float, 2> size, std::chrono::nanoseconds timestamp = {}, WindowID window = NO_WINDOW );

  /// Handles the window gaining or losing focus.
  void FocusWindow( input::PlatformEventHandler & handler, bool focused, std::chrono::nanoseconds timestamp = {}, WindowID window = NO_WINDOW );

  /// Puts the mouse at position at once, without any motion event, as a warp would.
  void SetMousePosition( std::array<float, 2> position );

  /// Sets the window MouseFocusWindow() returns (0 for none). The ID is not checked.
  void SetMouseFocusWindow( WindowID window ) noexcept;

  /// Returns whether the key was registered with TrackForPolling().
  [[nodiscard]] bool IsTracked( input::Key key ) const;

  /// Returns whether the button was registered with TrackForPolling().
  [[nodiscard]] bool IsTracked( input::MouseButton button ) const;

  /// Registers the key for IsDown(). Fails if the key is Unknown or out of range.
  void TrackForPolling( input::Key key ) override;

  /// Registers the button for IsDown(). Fails if the button is out of range.
  void TrackForPolling( input::MouseButton button ) override;

  /// Returns whether the key is held, from the presses and releases handled so far. Fails if the key is not registered.
  [[nodiscard]] bool IsDown( input::Key key ) const override;

  /// Returns whether the button is held, from the presses and releases handled so far. Fails if the button is not
  /// registered.
  [[nodiscard]] bool IsDown( input::MouseButton button ) const override;

  /// Returns the position from the motion handled so far and SetMousePosition().
  [[nodiscard]] std::array<float, 2> MousePosition() const override;

  /// Returns the window from SetMouseFocusWindow() (0 at first).
  [[nodiscard]] WindowID MouseFocusWindow() const override;

  /// Records the requested mode for the window. Fails if the window is not open or the mode is invalid.
  void SetCursorMode( WindowID window, input::CursorMode mode ) override;

  /// Returns the mode last requested for the window (Normal at first). Fails if the window is not open.
  [[nodiscard]] input::CursorMode CurrentCursorMode( WindowID window ) const override;

  /// Records that text input was started on the window. Fails if the window is not open.
  void StartTextInput( WindowID window ) override;

  /// Records that text input was stopped on the window. Fails if the window is not open.
  void StopTextInput( WindowID window ) override;

  /// Returns whether text input was last started rather than stopped on the window. Fails if the window is not open.
  [[nodiscard]] bool IsTextInputActive( WindowID window ) const override;

private:
  /// Returns the key's index. Fails if the key is Unknown or out of range.
  [[nodiscard]] static size_t IndexOf( input::Key key );

  /// Returns the button's index. Fails if the button is out of range.
  [[nodiscard]] static size_t IndexOf( input::MouseButton button );

  /// Fails unless the window manager has the window open.
  void CheckWindow( WindowID window ) const;

  /// Returns the window's recorded state, creating it with the defaults if needed. Fails if the window is not open.
  [[nodiscard]] WindowState & StateOf( WindowID window );

  /// Returns the window's recorded state, or the defaults. Fails if the window is not open.
  [[nodiscard]] WindowState StateOf( WindowID window ) const;

  /// Updates device state as the event is handled.
  void Apply( const PlatformInput & event );
};

}
