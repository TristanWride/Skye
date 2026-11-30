#pragma once

#include "skye/WindowID.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skye::window {

// The windowed size a window is opened with unless told otherwise.
inline constexpr std::array<int32_t, 2> DEFAULT_WINDOW_SIZE{ 1280, 720 };

// How a window covers the screen.
// Fullscreen is borderless fullscreen at the desktop's resolution: the display mode is never changed. Exclusive
// fullscreen with its own display mode is not supported yet.
enum class WindowMode : uint8_t {
  Windowed,
  Fullscreen,
};

// What a window is opened with. Sizes are in window coordinates, which may differ from pixels on high-density
// displays (see WindowManager::PixelSize()).
struct WindowDesc {
  std::string            title;
  std::array<int32_t, 2> size      = DEFAULT_WINDOW_SIZE; // Windowed size, kept for when a fullscreen window returns to windowed.
  WindowMode             mode      = WindowMode::Windowed;
  bool                   resizable = true;
  bool                   hidden    = false; // Opens without showing; Show() shows it.
};

// Opens, closes and controls the application's windows. Any number of windows may be open at once.
// An application owns one and passes it by reference, so tests can use a mock instead of the platform.
// Windows are named by WindowIDs. In debug builds they are generational (see IDConfig.hpp): once a window is closed
// its ID is stale, and every function taking a WindowID (except IsOpen()) fails with util::Fail for a stale or
// unknown ID, even after its slot is reused. Using one is a bug, so implementations provide CheckID() for it. Release
// builds have no generations and do not check.
// Sizes and positions are whole numbers in window coordinates; only PixelSize() is in pixels.
// A platform implementation reads every query from the platform each time, so it reflects changes the user made (a
// drag, a minimise) and nothing is cached. Changes are requests: the platform may apply them later (some apply them
// asynchronously), adjust them (sizes are clamped to the minimum and maximum) or ignore them (some platforms do not let
// applications place or maximise windows), so a query straight after a change may not show it.
// Functions are named OpenWindow() and CloseWindow() because <windows.h> defines CreateWindow and DestroyWindow as
// macros, which would rename them in any file that includes it.
// A window can be claimed by what draws it (see ClaimWindow()), so that only one thing draws a window and a window being
// drawn is not closed from under it. Claims are the manager's own bookkeeping and need no platform support.
// Not thread-safe. Platform implementations may require every call on the main thread (SDL does).
class WindowManager {
private:
  std::vector<std::pair<WindowID, const void *>> claims_; // Few: one per window being drawn.

public:
  virtual ~WindowManager() = default;

  // Opens a window and returns its ID. Fails if the size is not positive or the platform cannot open it.
  [[nodiscard]] virtual WindowID OpenWindow( const WindowDesc & desc ) = 0;

  // Closes the window. Its ID becomes stale.
  virtual void CloseWindow( WindowID window ) = 0;

  // Returns whether the ID names an open window. Never fails. Without generations (release builds) a closed window's
  // reused ID names the new window, so never decide behaviour with it.
  [[nodiscard]] virtual bool IsOpen( WindowID window ) const = 0;

  // Returns the IDs of all open windows.
  [[nodiscard]] virtual std::vector<WindowID> Windows() const = 0;

  // Returns how many windows are open.
  [[nodiscard]] virtual size_t WindowCount() const = 0;

  // Returns the window's title.
  [[nodiscard]] virtual std::string Title( WindowID window ) const = 0;

  // Returns the window's size in window coordinates.
  [[nodiscard]] virtual std::array<int32_t, 2> Size( WindowID window ) const = 0;

  // Returns the size of the window's drawable area in pixels, which is what a renderer draws to.
  [[nodiscard]] virtual std::array<int32_t, 2> PixelSize( WindowID window ) const = 0;

  // Returns how much content should be scaled on the window's display (1 on a standard-density display).
  [[nodiscard]] virtual float DisplayScale( WindowID window ) const = 0;

  // Returns the position of the window's top-left corner on the desktop.
  [[nodiscard]] virtual std::array<int32_t, 2> Position( WindowID window ) const = 0;

  // Returns the smallest size the window can have; 0 means no limit in that direction.
  [[nodiscard]] virtual std::array<int32_t, 2> MinimumSize( WindowID window ) const = 0;

  // Returns the largest size the window can have; 0 means no limit in that direction.
  [[nodiscard]] virtual std::array<int32_t, 2> MaximumSize( WindowID window ) const = 0;

  // Returns whether the window is windowed or fullscreen.
  [[nodiscard]] virtual WindowMode Mode( WindowID window ) const = 0;

  // Returns whether the window is minimised.
  [[nodiscard]] virtual bool IsMinimised( WindowID window ) const = 0;

  // Returns whether the window is maximised.
  [[nodiscard]] virtual bool IsMaximised( WindowID window ) const = 0;

  // Returns whether the window has input focus.
  [[nodiscard]] virtual bool IsFocused( WindowID window ) const = 0;

  // Returns whether the window is hidden.
  [[nodiscard]] virtual bool IsHidden( WindowID window ) const = 0;

  // Returns whether the user can resize the window.
  [[nodiscard]] virtual bool IsResizable( WindowID window ) const = 0;

  // Changes the window's title.
  virtual void SetTitle( WindowID window, std::string_view title ) = 0;

  // Requests a new size in window coordinates. Fails if the size is not positive.
  virtual void SetSize( WindowID window, std::array<int32_t, 2> size ) = 0;

  // Requests a new position on the desktop.
  virtual void SetPosition( WindowID window, std::array<int32_t, 2> position ) = 0;

  // Requests windowed or fullscreen. Fails if the mode is not a WindowMode.
  virtual void SetMode( WindowID window, WindowMode mode ) = 0;

  // Allows or stops the user resizing the window.
  virtual void SetResizable( WindowID window, bool resizable ) = 0;

  // Sets the smallest size the window can have; 0 means no limit in that direction. Fails if negative.
  virtual void SetMinimumSize( WindowID window, std::array<int32_t, 2> size ) = 0;

  // Sets the largest size the window can have; 0 means no limit in that direction. Fails if negative.
  virtual void SetMaximumSize( WindowID window, std::array<int32_t, 2> size ) = 0;

  // Requests that the window be minimised.
  virtual void Minimise( WindowID window ) = 0;

  // Requests that the window be maximised. Only resizable windows can be maximised.
  virtual void Maximise( WindowID window ) = 0;

  // Requests that a minimised or maximised window return to its normal size and position.
  virtual void Restore( WindowID window ) = 0;

  // Shows a hidden window.
  virtual void Show( WindowID window ) = 0;

  // Hides the window.
  virtual void Hide( WindowID window ) = 0;

  // Requests that the window be raised above other windows and given input focus.
  virtual void Raise( WindowID window ) = 0;

  // Claims the open window for the owner, which stands for whatever draws it: a render system claims each window it
  // makes a render target for, so a window is drawn by at most one render system. The owner is only compared, never
  // dereferenced. A claimed window cannot be closed. Fails if the window is not open or is already claimed, by this
  // owner or another.
  void ClaimWindow( WindowID window, const void * owner );

  // Lets go of the owner's claim on the window. Fails if the owner does not hold it.
  void ReleaseWindow( WindowID window, const void * owner );

  // Returns whether anything has claimed the window.
  [[nodiscard]] bool IsClaimed( WindowID window ) const noexcept;

protected:
  // Fails if the window is claimed: implementations call it first in CloseWindow(), since closing a window that is
  // still drawn is a bug.
  void CheckUnclaimed( WindowID window ) const;

  // Fails unless both components of a window size are positive.
  static void CheckSize( std::array<int32_t, 2> size );

  // Fails if either component of a size limit is negative (0 means no limit).
  static void CheckSizeLimit( std::array<int32_t, 2> limit );

  // Fails unless the mode is a WindowMode.
  static void CheckMode( WindowMode mode );
};

}
