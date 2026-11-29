#pragma once

#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/Event.hpp"
#include "skye/OptionsStore.hpp"
#include "skye/gfx/RenderSystem.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/window/WindowManager.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace skye {

// What an application wants after a frame.
enum class AppResult : uint8_t {
  Continue, // Run another frame.
  Success,  // Quit, reporting success (exit code 0).
  Failure,  // Quit, reporting failure (a non-zero exit code).
};

// The settings a game's options menus show and change, one store per area, each saved to its own file in the user's
// storage. Changes take effect at once but are kept only when the area is saved (OptionsStore::Save()); restoring the
// defaults (OptionsStore::RestoreDefaults()) also deletes the area's file. Games never touch the files themselves.
// Controls are the input system's own: a controls menu rebinds through input::InputSystem, then calls its
// SaveConfig() or RestoreDefaults().
struct AppSettings {
  // The renderer's options (see gfx::Renderer2D::GetOptions()), saved in graphics.ini in a section per backend
  // ("graphics.sdl_gpu"), so switching backends keeps each one's choices. Loaded before CreateApp() is called, so the
  // first frame uses the saved choices.
  OptionsStore & graphics;
};

// The engine services an application uses, owned by Skye's app runner. They are created before CreateApp() is called
// and destroyed after the application is, so the references stay valid for the application's whole lifetime.
struct AppContext {
  EntityRegistry &        registry;
  EventSystem &           events;
  input::InputSystem &    input;
  window::WindowManager & windows;
  gfx::RenderSystem &     render;   // Games draw by giving entities its components.
  ConfigManager &         config;   // Every system's config files; games may take handlers for their own.
  AppSettings             settings; // For options menus.
};

// The names a game's user data, such as its settings, is kept under: on desktops, the folder
// <user data>/<organisation>/<application>. They should never change once the game has shipped, or players lose their
// settings.
struct AppIdentity {
  std::string organisation = "Skye";
  std::string application  = "Skye App";

  // Compares every field.
  friend bool operator==( const AppIdentity &, const AppIdentity & ) = default;
};

// Sets the game's identity before the app runner starts, from a constant at namespace scope in one of the game's own
// source files (not a library's, which the linker could drop):
//
//   const skye::AppIdentityRegistration APP_IDENTITY{ { .organisation = "My Studio", .application = "My Game" } };
//
// It runs during static initialisation, before main(), so the runner can open the user's storage and load the saved
// settings before CreateApp(). A game that registers nothing gets AppIdentity's defaults. Register once; a later
// registration replaces an earlier one.
class AppIdentityRegistration {
public:
  // Makes the identity the one GetAppIdentity() returns.
  explicit AppIdentityRegistration( AppIdentity identity );
};

// Returns the game's registered identity, or AppIdentity's defaults if it registered none.
[[nodiscard]] const AppIdentity & GetAppIdentity();

// An application run by Skye. The game subclasses it and returns one from CreateApp(). Construction is the
// application's initialisation and destruction its shutdown: the runner destroys it before the engine services.
//
// Skye owns the main loop and the platform. Platform events are handed to the input system as they arrive, between
// frames, so input components receive their events before the frame that follows them. Each frame then runs, in
// order:
//   1. InputSystem::PollStates(), which delivers each state's Changed.
//   2. EventSystem::ProcessEvents(), which delivers every queued event, including those queued by input handlers
//      since the last frame and by the previous Iterate().
//   3. Iterate().
//   4. gfx::RenderSystem::Render(), if Iterate() returned Continue, which draws the components as Iterate() left them.
//      With the SDL runner it waits for each rendered window's vsync, which paces the loop to the display.
// So Iterate() sees everything the frame's input produced. Events it queues are delivered at the start of the next
// frame; events still queued when the application quits are dropped.
class App {
public:
  virtual ~App() = default;

  // Runs one frame and says whether to go on. Throwing quits with failure.
  [[nodiscard]] virtual AppResult Iterate() = 0;
};

// Defined by the game, not by Skye: creates the application, once, after the engine services. The context outlives
// the application. args are the command-line arguments, args[0] usually the program. Returning null or throwing fails
// initialisation, and the program exits with failure without running a frame.
[[nodiscard]] std::unique_ptr<App> CreateApp( AppContext & context, std::span<char * const> args );

}
