#pragma once

#include "skye/IDAllocator.hpp"
#include "skye/WindowID.hpp"
#include "skye/window/WindowManager.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// Forward-declared so this header does not pull in SDL.
struct SDL_Window;

namespace skye::sdl {

/// Told by an SDLWindowManager just before it destroys a window, so SDL-based code holding on to the window (such as a
/// render target's swapchain claim) can let go of it first, or fail if it cannot.
class SDLWindowObserver {
public:
  virtual ~SDLWindowObserver() = default;

  /// Called just before the window is destroyed, while its SDL_Window is still valid. Must not open or close windows.
  virtual void OnWindowClosing( WindowID window, SDL_Window * native ) = 0;
};

/// WindowManager backed by SDL 3. Constructing one initialises SDL's video subsystem (which also initialises its
/// events subsystem) and destroying it closes every window it opened, then quits the subsystem again; SDL counts
/// initialisations, so other users of the subsystem are unaffected. SDL_SetHint( SDL_HINT_VIDEO_DRIVER, ... ) before
/// constructing it chooses the video driver (for example "offscreen" for tests without a display).
/// Every query reads SDL's current state (SDL_GetWindowFlags(), SDL_GetWindowSize() and so on). Changes are passed to
/// SDL as requests and SDL's failures are ignored, since a platform refusing one (for example Wayland refusing to place
/// a window) is not an error; invalid arguments still fail. Changes to a hidden window's mode, minimised or maximised
/// state are held by SDL until it is shown.
/// Windows are opened with SDL_WINDOW_HIGH_PIXEL_DENSITY, so PixelSize() is the real drawable size on high-density
/// displays. Fullscreen uses SDL's borderless desktop fullscreen (a null fullscreen display mode).
/// Platform-specific hooks for other SDL-based code (such as a render system creating a surface) belong on this class, not
/// on WindowManager. Observers added with AddObserver() hear about every window before it is destroyed, by
/// CloseWindow() or by the destructor.
/// Not thread-safe: SDL requires every call on the main thread.
class SDLWindowManager final : public window::WindowManager {
private:
  /// Initialises SDL's video subsystem for as long as it lives.
  struct VideoSubsystem {
    /// Fails with SDL's error if the subsystem cannot be initialised.
    explicit VideoSubsystem();
    ~VideoSubsystem();

    VideoSubsystem( const VideoSubsystem & )             = delete;
    VideoSubsystem & operator=( const VideoSubsystem & ) = delete;
  };

  /// Destroys an SDL window. Defined where SDL is included.
  struct WindowDeleter {
    void operator()( SDL_Window * window ) const noexcept;
  };

  struct Slot {
    std::unique_ptr<SDL_Window, WindowDeleter> window; ///< Null while the slot is free.
    WindowID                                   id{ NO_WINDOW };
    uint32_t                                   sdlID{ 0 }; ///< SDL_WindowID, fixed for the window's lifetime.
  };

private:
  /// Declared first so it is destroyed last, after every window.
  VideoSubsystem                                video_;
  IDAllocator<WindowID, WINDOW_GENERATION_BITS> ids_{ FIRST_WINDOW_ID }; ///< NO_WINDOW is never valid.
  std::vector<Slot>                             slots_;                  ///< Indexed by the ID's index.
  std::vector<SDLWindowObserver *>              observers_;

public:
  /// Initialises SDL's video subsystem. Fails with SDL's error if it cannot.
  explicit SDLWindowManager();

  SDLWindowManager( const SDLWindowManager & )             = delete;
  SDLWindowManager & operator=( const SDLWindowManager & ) = delete;

  /// Closes every open window, telling the observers first, then quits SDL's video subsystem.
  ~SDLWindowManager() override;

  /// Returns the window's SDL_Window, for SDL-based code that needs it. Fails if the ID is unknown or closed (and, in
  /// debug builds only, stale). The pointer is valid until the window is closed.
  [[nodiscard]] SDL_Window * NativeWindow( WindowID window ) const;

  /// Returns the ID of the open window with the given SDL_WindowID (as SDL events carry), or nothing if this manager
  /// has no such window. Named so as not to clash with the FindWindow macro from `<windows.h>`.
  [[nodiscard]] std::optional<WindowID> FromSDLWindowID( uint32_t sdlWindowID ) const;

  /// Tells the observer about every window this manager destroys from now on, until it is removed. The observer is not
  /// owned and must be removed before it is destroyed. Fails if it is already added.
  void AddObserver( SDLWindowObserver & observer );

  /// Stops telling the observer about windows. Fails if it was not added.
  void RemoveObserver( SDLWindowObserver & observer );

  /// Opens a window with SDL_CreateWindow(). Fails if the size is not positive, the mode is invalid or SDL fails.
  [[nodiscard]] WindowID OpenWindow( const window::WindowDesc & desc ) override;

  /// Tells the observers, then destroys the window with SDL_DestroyWindow().
  void CloseWindow( WindowID window ) override;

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

  /// Returns SDL_GetWindowTitle().
  [[nodiscard]] std::string Title( WindowID window ) const override;

  /// Returns SDL_GetWindowSize().
  [[nodiscard]] std::array<int32_t, 2> Size( WindowID window ) const override;

  /// Returns SDL_GetWindowSizeInPixels().
  [[nodiscard]] std::array<int32_t, 2> PixelSize( WindowID window ) const override;

  /// Returns SDL_GetWindowDisplayScale(), which is 0 if SDL cannot tell.
  [[nodiscard]] float DisplayScale( WindowID window ) const override;

  /// Returns SDL_GetWindowPosition().
  [[nodiscard]] std::array<int32_t, 2> Position( WindowID window ) const override;

  /// Returns SDL_GetWindowMinimumSize().
  [[nodiscard]] std::array<int32_t, 2> MinimumSize( WindowID window ) const override;

  /// Returns SDL_GetWindowMaximumSize().
  [[nodiscard]] std::array<int32_t, 2> MaximumSize( WindowID window ) const override;

  /// Returns Fullscreen if SDL_WINDOW_FULLSCREEN is set.
  [[nodiscard]] window::WindowMode Mode( WindowID window ) const override;

  /// Returns whether SDL_WINDOW_MINIMIZED is set.
  [[nodiscard]] bool IsMinimised( WindowID window ) const override;

  /// Returns whether SDL_WINDOW_MAXIMIZED is set.
  [[nodiscard]] bool IsMaximised( WindowID window ) const override;

  /// Returns whether SDL_WINDOW_INPUT_FOCUS is set.
  [[nodiscard]] bool IsFocused( WindowID window ) const override;

  /// Returns whether SDL_WINDOW_HIDDEN is set.
  [[nodiscard]] bool IsHidden( WindowID window ) const override;

  /// Returns whether SDL_WINDOW_RESIZABLE is set.
  [[nodiscard]] bool IsResizable( WindowID window ) const override;

  /// Calls SDL_SetWindowTitle().
  void SetTitle( WindowID window, std::string_view title ) override;

  /// Calls SDL_SetWindowSize(). Fails if the size is not positive.
  void SetSize( WindowID window, std::array<int32_t, 2> size ) override;

  /// Calls SDL_SetWindowPosition().
  void SetPosition( WindowID window, std::array<int32_t, 2> position ) override;

  /// Calls SDL_SetWindowFullscreen(), selecting borderless desktop fullscreen. Fails if the mode is invalid.
  void SetMode( WindowID window, window::WindowMode mode ) override;

  /// Calls SDL_SetWindowResizable().
  void SetResizable( WindowID window, bool resizable ) override;

  /// Calls SDL_SetWindowMinimumSize(). Fails if negative.
  void SetMinimumSize( WindowID window, std::array<int32_t, 2> size ) override;

  /// Calls SDL_SetWindowMaximumSize(). Fails if negative.
  void SetMaximumSize( WindowID window, std::array<int32_t, 2> size ) override;

  /// Calls SDL_MinimizeWindow().
  void Minimise( WindowID window ) override;

  /// Calls SDL_MaximizeWindow().
  void Maximise( WindowID window ) override;

  /// Calls SDL_RestoreWindow().
  void Restore( WindowID window ) override;

  /// Calls SDL_ShowWindow().
  void Show( WindowID window ) override;

  /// Calls SDL_HideWindow().
  void Hide( WindowID window ) override;

  /// Calls SDL_RaiseWindow().
  void Raise( WindowID window ) override;

private:
  /// Returns the open window's SDL_Window. Fails if the ID is unknown or closed (and, in debug builds, stale).
  [[nodiscard]] SDL_Window * Get( WindowID window ) const;

  /// Fails if no window is open at the ID's index, in every build (and, in debug builds, if the ID is stale).
  void CheckOpen( WindowID window ) const;

  /// Returns the open window's slot. Fails as CheckOpen() does.
  [[nodiscard]] const Slot & OpenSlot( WindowID window ) const;

  /// Tells every observer that the slot's window is about to be destroyed.
  void NotifyClosing( const Slot & slot ) const;

  /// Returns whether the open window has every given SDL_WindowFlags bit set. Fails if the ID is unknown or stale.
  [[nodiscard]] bool HasFlags( WindowID window, uint64_t flags ) const;
};

}
