#pragma once

#include "skye/IDAllocator.hpp"
#include "skye/WindowID.hpp"
#include "skye/window/WindowManager.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace skye::testing {

/// Told by a MockWindowManager just before it closes a window, like the SDL window manager's observers.
class MockWindowObserver {
public:
  /// Does nothing itself: observers are owned and destroyed by whoever registered them.
  virtual ~MockWindowObserver() = default;

  /// Called just before the window is closed, while its ID is still valid. May fail to refuse the close.
  virtual void OnWindowClosing( WindowID window ) = 0;
};

/// WindowManager that keeps each window's state itself instead of asking a platform. Every change applies at once, as a
/// platform that honoured every request immediately would:
/// - SetSize() and new size limits clamp the size to the minimum and maximum, as SDL does.
/// - A window opened shown, Raise() on a shown window that is not minimised, and SimulateFocus( window, true ) give
///   that window focus and take it from every other window. Hiding or minimising a window takes its focus.
/// - Maximise() does nothing to a window that is not resizable. Restore() clears both minimised and maximised.
/// - Fullscreen changes only the mode: the mock has no display, so the size stays the windowed size.
/// Windows open at position ( 0, 0 ) with a display scale of 1; PixelSize() is the size times the display scale,
/// rounded. SimulateFocus() and SimulateDisplayScale() stand in for changes only the platform or the user make.
/// Observers added with AddObserver() hear about every window CloseWindow() closes, before it does, as the SDL window
/// manager's observers do.
class MockWindowManager final : public window::WindowManager {
private:
  struct MockWindow {
    WindowID               id{ NO_WINDOW }; ///< NO_WINDOW while the slot is free.
    std::string            title;
    std::array<int32_t, 2> size{};
    std::array<int32_t, 2> position{};
    std::array<int32_t, 2> minimumSize{};
    std::array<int32_t, 2> maximumSize{};
    float                  displayScale{ 1.0f };
    window::WindowMode     mode{ window::WindowMode::Windowed };
    bool                   resizable{ false };
    bool                   hidden{ false };
    bool                   minimised{ false };
    bool                   maximised{ false };
    bool                   focused{ false };
  };

private:
  IDAllocator<WindowID, WINDOW_GENERATION_BITS> ids_{ FIRST_WINDOW_ID }; ///< NO_WINDOW is never valid.
  std::vector<MockWindow>                       windows_;                ///< Indexed by the ID's index.
  std::vector<MockWindowObserver *>             observers_;

public:
  /// Starts with no windows.
  explicit MockWindowManager() = default;

  MockWindowManager( const MockWindowManager & )             = delete;
  MockWindowManager & operator=( const MockWindowManager & ) = delete;

  /// Gives the window focus (taking it from every other window), or takes its focus away, as the user clicking between
  /// windows would, whatever its state.
  void SimulateFocus( WindowID window, bool focused );

  /// Sets the window's display scale, as moving it to another display would. Fails unless the scale is positive.
  void SimulateDisplayScale( WindowID window, float scale );

  /// Opens a window with the description's state. Fails if the size is not positive or the mode is invalid.
  [[nodiscard]] WindowID OpenWindow( const window::WindowDesc & desc ) override;

  /// Closes the window.
  void CloseWindow( WindowID window ) override;

  /// Tells the observer about every window closed from now on, until it is removed. The observer is not owned and must
  /// be removed before it is destroyed. Fails if it is already added.
  void AddObserver( MockWindowObserver & observer );

  /// Stops telling the observer about windows. Fails if it was not added.
  void RemoveObserver( MockWindowObserver & observer );

  /// Returns whether the ID names an open window. Without generations (release builds) a closed window's reused ID
  /// names the new window, so never decide behaviour with it.
  [[nodiscard]] bool IsOpen( WindowID window ) const override;

  /// Fails if the ID is not an open window's (it is stale, or was never opened). Does nothing in builds without
  /// generations (see ID_GENERATIONS). A debug check only: never branch on it or rely on it for behaviour.
  constexpr void CheckID( WindowID window ) const {
    ids_.CheckID( window );
  }

  /// Returns the IDs of all open windows, in slot order.
  [[nodiscard]] std::vector<WindowID> Windows() const override;

  /// Returns how many windows are open.
  [[nodiscard]] size_t WindowCount() const override;

  /// Returns the stored title.
  [[nodiscard]] std::string Title( WindowID window ) const override;

  /// Returns the stored size.
  [[nodiscard]] std::array<int32_t, 2> Size( WindowID window ) const override;

  /// Returns the size times the display scale, rounded.
  [[nodiscard]] std::array<int32_t, 2> PixelSize( WindowID window ) const override;

  /// Returns the display scale (1 unless simulated).
  [[nodiscard]] float DisplayScale( WindowID window ) const override;

  /// Returns the stored position.
  [[nodiscard]] std::array<int32_t, 2> Position( WindowID window ) const override;

  /// Returns the stored minimum size.
  [[nodiscard]] std::array<int32_t, 2> MinimumSize( WindowID window ) const override;

  /// Returns the stored maximum size.
  [[nodiscard]] std::array<int32_t, 2> MaximumSize( WindowID window ) const override;

  /// Returns the stored mode.
  [[nodiscard]] window::WindowMode Mode( WindowID window ) const override;

  /// Returns whether the window is minimised.
  [[nodiscard]] bool IsMinimised( WindowID window ) const override;

  /// Returns whether the window is maximised.
  [[nodiscard]] bool IsMaximised( WindowID window ) const override;

  /// Returns whether the window has focus.
  [[nodiscard]] bool IsFocused( WindowID window ) const override;

  /// Returns whether the window is hidden.
  [[nodiscard]] bool IsHidden( WindowID window ) const override;

  /// Returns whether the window is resizable.
  [[nodiscard]] bool IsResizable( WindowID window ) const override;

  /// Stores the title.
  void SetTitle( WindowID window, std::string_view title ) override;

  /// Stores the size, clamped to the size limits. Fails if the size is not positive.
  void SetSize( WindowID window, std::array<int32_t, 2> size ) override;

  /// Stores the position.
  void SetPosition( WindowID window, std::array<int32_t, 2> position ) override;

  /// Stores the mode. Fails if the mode is invalid.
  void SetMode( WindowID window, window::WindowMode mode ) override;

  /// Stores whether the window is resizable.
  void SetResizable( WindowID window, bool resizable ) override;

  /// Stores the minimum size and grows the window to it if needed. Fails if negative.
  void SetMinimumSize( WindowID window, std::array<int32_t, 2> size ) override;

  /// Stores the maximum size and shrinks the window to it if needed. Fails if negative.
  void SetMaximumSize( WindowID window, std::array<int32_t, 2> size ) override;

  /// Minimises the window and takes its focus.
  void Minimise( WindowID window ) override;

  /// Maximises the window if it is resizable, and un-minimises it.
  void Maximise( WindowID window ) override;

  /// Clears minimised and maximised.
  void Restore( WindowID window ) override;

  /// Shows the window. Focus does not change.
  void Show( WindowID window ) override;

  /// Hides the window and takes its focus.
  void Hide( WindowID window ) override;

  /// Gives the window focus if it is shown and not minimised.
  void Raise( WindowID window ) override;

private:
  /// Returns the open window's state, as a const reference on a const manager. Fails if the ID is unknown or closed
  /// (and, in debug builds, stale), in every build.
  template <class Self>
  [[nodiscard]] auto & Get( this Self & self, WindowID window ) {
    self.CheckID( window );
    const auto index = static_cast<size_t>( self.ids_.IndexOf( window ) );
    if ( index >= self.windows_.size() || self.windows_[index].id == NO_WINDOW )
      util::Fail( "Window {} is not open.", window );

    return self.windows_[index];
  }

  /// Gives the window focus and takes it from every other window.
  void Focus( MockWindow & window );

  /// Clamps the window's size to its size limits.
  static void Clamp( MockWindow & window );
};

}
