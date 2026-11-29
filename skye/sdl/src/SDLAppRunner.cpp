#include "skye/App.hpp"
#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/Event.hpp"
#include "skye/OptionsStore.hpp"
#include "skye/Util.hpp"
#include "skye/gfx/GraphicsSettings.hpp"
#include "skye/gfx/RenderSystem.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/input/PlatformKey.hpp"
#include "skye/sdl/SDLGPURenderer2D.hpp"
#include "skye/sdl/SDLInputService.hpp"
#include "skye/sdl/SDLStorage.hpp"
#include "skye/sdl/SDLWindowManager.hpp"

// Makes SDL_main.h define the program's entry point (main(), and WinMain() on Windows), which runs the SDL_App*
// callbacks below.
#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstddef>
#include <exception>
#include <memory>
#include <span>
#include <string>

namespace skye {

// Runs the game's App under SDL's main callbacks, which delegate to it. A class rather than code in the callbacks so
// that PlatformKey can befriend it. Owns the engine services and the app; SDL holds it as SDL_AppInit()'s appstate.
class SDLAppRunner {
private:
  // In construction order: each service borrows those above it. They are destroyed in reverse, so the app goes first
  // and the services it used outlive it.
  SDLStorage               storage_{ GetAppIdentity().organisation, GetAppIdentity().application };
  EntityRegistry           registry_;
  EventSystem              events_;
  ConfigManager            config_{ storage_ };
  window::SDLWindowManager windows_; // Initialises SDL's video subsystem, making this the main thread.
  input::SDLInputService   service_{ windows_ };
  input::InputSystem       input_{ registry_, service_, config_ };
  gfx::SDLGPURenderer2D    renderer_{ windows_ };
  gfx::RenderSystem        render_{ registry_, renderer_, windows_ };
  OptionsStore             graphicsSettings_{ gfx::MakeGraphicsSettings( storage_, renderer_ ) };
  AppContext               context_{ registry_, events_, input_, windows_, render_, config_, AppSettings{ graphicsSettings_ } };
  std::unique_ptr<App>     app_;

public:
  // Creates the engine services, loads the saved settings (logging anything it skips), then creates the game's app.
  // Fails if CreateApp() returns null; lets its exceptions through.
  explicit SDLAppRunner( std::span<char * const> args );

  SDLAppRunner( const SDLAppRunner & )             = delete;
  SDLAppRunner & operator=( const SDLAppRunner & ) = delete;

  // Hands one SDL event to the input system, which delivers its input events before returning.
  void HandleEvent( const SDL_Event & event );

  // Runs one frame: polls the states, delivers the queued events, runs the app's Iterate(), then renders if the app
  // goes on.
  [[nodiscard]] AppResult Iterate();

private:
  // Logs what the input system skipped of the saved controls since the last call. It reads them when created and
  // applies them as the app creates its inputs, which may happen at any time.
  void LogConfigMessages();
};

SDLAppRunner::SDLAppRunner( std::span<char * const> args ) {
  // Before the app, so its first frame uses the saved choices. A bad file only costs its bad parts, never the start.
  for ( const std::string & message : graphicsSettings_.Load() )
    SDL_LogWarn( SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str() );

  app_ = CreateApp( context_, args );
  LogConfigMessages();
  if ( app_ == nullptr ) util::Fail( "CreateApp() returned no app" );
}

void SDLAppRunner::HandleEvent( const SDL_Event & event ) {
  service_.HandleEvent( event, input_.EventHandler( input::PlatformKey{} ) );
}

AppResult SDLAppRunner::Iterate() {
  // SDL pumps the frame's events and hands each to SDL_AppEvent() before this runs, so SDL's key state is current for
  // PollStates(). The queued events go out next, so Iterate() sees everything the frame's input produced; events it
  // queues itself are delivered at the start of the next frame.
  input_.PollStates( input::PlatformKey{} );
  events_.ProcessEvents();
  const AppResult result = app_->Iterate();
  LogConfigMessages();
  if ( result == AppResult::Continue ) render_.Render();
  return result;
}

void SDLAppRunner::LogConfigMessages() {
  for ( const std::string & message : input_.TakeConfigMessages() )
    SDL_LogWarn( SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str() );
}

}

namespace {

// Runs a callback's work and returns its result, or SDL_APP_FAILURE if it throws. Exceptions must not cross into SDL.
template <class Work>
SDL_AppResult Guard( Work && work ) noexcept {
  try {
    return work();
  } catch ( const skye::util::Failure & ) {
    // util::Fail() has already printed the message.
  } catch ( const std::exception & exception ) {
    SDL_LogError( SDL_LOG_CATEGORY_APPLICATION, "%s", exception.what() );
  } catch ( ... ) {
    SDL_LogError( SDL_LOG_CATEGORY_APPLICATION, "Unknown exception" );
  }
  return SDL_APP_FAILURE;
}

// Returns SDL's equivalent of an app's result. Values outside AppResult are failures.
[[nodiscard]] SDL_AppResult ToSDL( skye::AppResult result ) noexcept {
  switch ( result ) {
    case skye::AppResult::Continue:
      return SDL_APP_CONTINUE;
    case skye::AppResult::Success:
      return SDL_APP_SUCCESS;
    case skye::AppResult::Failure:
      return SDL_APP_FAILURE;
  }
  return SDL_APP_FAILURE;
}

// Returns the runner SDL_AppInit() stored as appstate.
[[nodiscard]] skye::SDLAppRunner & RunnerOf( void * appstate ) noexcept {
  return *static_cast<skye::SDLAppRunner *>( appstate );
}

}

SDL_AppResult SDL_AppInit( void ** appstate, int argc, char * argv[] ) {
  return Guard( [&] {
    // SDL keeps appstate as an opaque pointer until SDL_AppQuit(), which takes ownership back and deletes it.
    *appstate = std::make_unique<skye::SDLAppRunner>( std::span<char * const>{ argv, static_cast<size_t>( argc ) } ).release();
    return SDL_APP_CONTINUE;
  } );
}

SDL_AppResult SDL_AppEvent( void * appstate, SDL_Event * event ) {
  // SDL may call this on whichever thread pushed the event, concurrently with SDL_AppIterate(). The input system is not
  // thread-safe, so events from other threads are dropped. SDL pushes its own events (input, windows, quit) on the main
  // thread.
  if ( !SDL_IsMainThread() ) return SDL_APP_CONTINUE;

  // Quitting is the app's decision, made in Iterate(): a quit request reaches it as the Quit() input.
  return Guard( [&] {
    RunnerOf( appstate ).HandleEvent( *event );
    return SDL_APP_CONTINUE;
  } );
}

SDL_AppResult SDL_AppIterate( void * appstate ) {
  return Guard( [&] { return ToSDL( RunnerOf( appstate ).Iterate() ); } );
}

void SDL_AppQuit( void * appstate, SDL_AppResult ) {
  // Null if SDL_AppInit() failed. Destroys the app, then the engine services in reverse order of creation.
  std::unique_ptr<skye::SDLAppRunner>{ static_cast<skye::SDLAppRunner *>( appstate ) }.reset();
}
