#pragma once

#include "skye/Entity.hpp"
#include "skye/Event.hpp"
#include "skye/gfx/RenderSystem.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/window/WindowManager.hpp"

#include <cstdint>
#include <memory>
#include <span>

namespace skye {

// What an application wants after a frame.
enum class AppResult : uint8_t {
  Continue, // Run another frame.
  Success,  // Quit, reporting success (exit code 0).
  Failure,  // Quit, reporting failure (a non-zero exit code).
};

// The engine services an application uses, owned by Skye's app runner. They are created before CreateApp() is called
// and destroyed after the application is, so the references stay valid for the application's whole lifetime.
struct AppContext {
  EntityRegistry &        registry;
  EventSystem &           events;
  input::InputSystem &    input;
  window::WindowManager & windows;
  gfx::RenderSystem &     render; // Games draw by giving entities its components.
};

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
