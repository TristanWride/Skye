#pragma once

#include "skye/Clock.hpp"
#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/Event.hpp"
#include "skye/FrameTime.hpp"
#include "skye/gfx/RenderSystem2D.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/window/WindowManager.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace skye {

/// The names an AppIdentity starts with.
inline constexpr std::string_view DEFAULT_ORGANISATION = "Skye";
inline constexpr std::string_view DEFAULT_APPLICATION  = "Skye App";

/// What an application wants after a frame.
enum class AppResult : uint8_t {
  Continue, ///< Run another frame.
  Success,  ///< Quit, reporting success (exit code 0).
  Failure,  ///< Quit, reporting failure (a non-zero exit code).
};

/// The engine services an application uses, owned by Skye's app runner. They are created before CreateApp() is called
/// and destroyed after the application is, so the references stay valid for the application's whole lifetime.
///
/// Each system keeps its own saved config and reads it when the runner creates it, before CreateApp(), so the first
/// frame uses the saved choices. Options menus change values at once and keep them only when asked: a graphics menu
/// goes through render (GetOptions(), then SaveConfig() or RestoreDefaults()), a controls menu through
/// input (rebinding, then SaveConfig() or RestoreDefaults()). Games never touch those files themselves.
struct AppContext {
  EntityRegistry &        registry;
  EventSystem &           events;
  input::InputSystem &    input; ///< Also the saved controls.
  window::WindowManager & windows;
  gfx::RenderSystem2D &   render; ///< Games draw by giving entities its components; GetOptions() has the graphics options.
  ConfigManager &         config; ///< Every system's config files; games may take handlers for their own.
  const Clock &           clock;  ///< For the rare "now" in the middle of a frame; gameplay uses the FrameTime Iterate() receives.
};

/// The names a game's user data, such as its settings, is kept under: on desktops, the folder
/// `<user data>/<organisation>/<application>`. They should never change once the game has shipped, or players lose
/// their settings.
struct AppIdentity {
  std::string organisation{ DEFAULT_ORGANISATION };
  std::string application{ DEFAULT_APPLICATION };

  /// Compares every field.
  friend bool operator==( const AppIdentity &, const AppIdentity & ) = default;
};

/// Sets the game's identity before the app runner starts, from a constant at namespace scope in one of the game's own
/// source files (not a library's, which the linker could drop):
///
/// ```cpp
/// const skye::AppIdentityRegistration APP_IDENTITY{ { .organisation = "My Studio", .application = "My Game" } };
/// ```
///
/// It runs during static initialisation, before main(), so the runner can open the user's storage and load the saved
/// settings before CreateApp(). A game that registers nothing gets AppIdentity's defaults. Register once; a later
/// registration replaces an earlier one.
class AppIdentityRegistration {
public:
  /// Makes the identity the one GetAppIdentity() returns.
  explicit AppIdentityRegistration( AppIdentity identity );
};

/// Returns the game's registered identity, or AppIdentity's defaults if it registered none.
[[nodiscard]] const AppIdentity & GetAppIdentity();

/// An application run by Skye. The game subclasses it and returns one from CreateApp(). Construction is the
/// application's initialisation and destruction its shutdown: the runner destroys it before the engine services.
///
/// Skye owns the main loop and the platform. Platform events are handed to the input system as they arrive, between
/// frames, so input listeners receive their events before the frame that follows them. Each frame then runs, in
/// order:
///
///   0. The runner samples the clock once, at the very start, and computes the frame's FrameTime from it.
///   1. InputSystem::PollStates(), which delivers each state's Changed, stamped with the frame's now.
///   2. EventSystem::ProcessEvents(), which delivers every queued event, including those queued by input handlers
///      since the last frame and by the previous Iterate().
///   3. Iterate( frame ).
///   4. gfx::RenderSystem2D::Render(), if Iterate() returned Continue, which draws the components as Iterate() left them.
///      With the SDL runner it waits for each rendered window's vsync, which paces the loop to the display.
///
/// So Iterate() sees everything the frame's input produced. Time is the game's to use as it likes: it gets the frame's
/// time and builds anything more (a fixed timestep, a time scale) from it. Input events are stamped on the same clock,
/// so an event's timestamp can be compared with FrameTime::now. Events it queues are delivered at the start of the next
/// frame; events still queued when the application quits are dropped.
class App {
public:
  virtual ~App() = default;

  /// Runs one frame, whose time is frame, and says whether to go on. Throwing quits with failure.
  [[nodiscard]] virtual AppResult Iterate( const FrameTime & frame ) = 0;
};

/// Defined by the game, not by Skye: creates the application, once, after the engine services. The context outlives
/// the application. args are the command-line arguments, args[0] usually the program. Returning null or throwing fails
/// initialisation, and the program exits with failure without running a frame.
[[nodiscard]] std::unique_ptr<App> CreateApp( AppContext & context, std::span<char * const> args );

}
