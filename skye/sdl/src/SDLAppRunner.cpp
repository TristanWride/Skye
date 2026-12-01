#include "skye/App.hpp"
#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/Event.hpp"
#include "skye/FrameTime.hpp"
#include "skye/Util.hpp"
#include "skye/gfx/RenderSystem2D.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/input/PlatformKey.hpp"
#include "skye/sdl/SDLClock.hpp"
#if SKYE_SDL_GPU
#include "skye/sdl/SDLGPURenderSystem2D.hpp"
#endif
#include "skye/sdl/SDLInputService.hpp"
#include "skye/sdl/SDLStorage.hpp"
#include "skye/sdl/SDLWindowManager.hpp"

/// Makes SDL_main.h define the program's entry point (main(), and WinMain() on Windows), which runs the SDL_App*
/// callbacks below.
#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <array>
#include <cstddef>
#include <exception>
#include <memory>
#include <span>
#include <string>

namespace skye::sdl {

namespace {

// The 2D render systems this platform has, the first being the default. Listed here, not registered when the program
// starts, so the choice is plain data.
#if SKYE_SDL_GPU
constexpr auto RENDER_SYSTEMS_2D = std::array{ SDL_GPU_RENDER_SYSTEM_2D };
#else
#error "SDLAppRunner needs a 2D render system: build Skye with SKYE_SDL_GPU on."
#endif

}

/// Runs the game's App under SDL's main callbacks, which delegate to it. A class rather than code in the callbacks so
/// that PlatformKey can befriend it. Owns the engine services and the app; SDL holds it as SDL_AppInit()'s appstate.
class SDLAppRunner {
private:
  /// In construction order: each service borrows those above it. They are destroyed in reverse, so the app goes first
  /// and the services it used outlive it.
  SDLClock                             clock_;
  FrameTimer                           frameTimer_;
  SDLStorage                           storage_{ GetAppIdentity().organisation, GetAppIdentity().application };
  EntityRegistry                       registry_;
  EventSystem                          events_;
  ConfigManager                        config_{ storage_ };
  SDLWindowManager                     windows_; ///< Initialises SDL's video subsystem, making this the main thread.
  SDLInputService                      service_{ windows_ };
  input::InputSystem                   input_{ service_, config_ };
  std::unique_ptr<gfx::RenderSystem2D> render_; ///< The saved choice among the SDL layer's; reads its saved options itself.
  AppContext                           context_;
  std::unique_ptr<App>                 app_;

public:
  /// Creates the engine services, each reading its own saved config, then creates the game's app and logs what the
  /// services skipped of their config. Fails if CreateApp() returns null; lets its exceptions through.
  explicit SDLAppRunner( std::span<char * const> args );

  SDLAppRunner( const SDLAppRunner & )             = delete;
  SDLAppRunner & operator=( const SDLAppRunner & ) = delete;

  /// Hands one SDL event to the input system, which delivers its input events before returning.
  void HandleEvent( const SDL_Event & event );

  /// Runs one frame: samples the clock for the frame's time, polls the states, delivers the queued events, runs the
  /// app's Iterate(), then renders if the app goes on.
  [[nodiscard]] AppResult Iterate();

private:
  /// Logs what the render system and the input system skipped of their saved config since the last call. The render
  /// system reports only what it skipped when created; the input system reads the saved controls when created and
  /// applies them as the app creates its inputs, which may happen at any time.
  void LogConfigMessages();
};

SDLAppRunner::SDLAppRunner( std::span<char * const> args )
  : render_{ gfx::FindRenderSystem2D( RENDER_SYSTEMS_2D, registry_, windows_, config_ ) }
  , context_{ registry_, events_, input_, windows_, *render_, config_, clock_ } {
  app_ = CreateApp( context_, args );
  LogConfigMessages();
  if ( app_ == nullptr ) util::Fail( "CreateApp() returned no app" );
}

void SDLAppRunner::HandleEvent( const SDL_Event & event ) {
  service_.HandleEvent( event, input_.EventHandler( input::PlatformKey{} ) );
}

AppResult SDLAppRunner::Iterate() {
  // The clock is sampled once, here, so that the whole frame shares one "now".
  const FrameTime frame = frameTimer_.Tick( clock_.Now() );

  // SDL pumps the frame's events and hands each to SDL_AppEvent() before this runs, so SDL's key state is current for
  // PollStates(). The queued events go out next, so Iterate() sees everything the frame's input produced; events it
  // queues itself are delivered at the start of the next frame.
  input_.PollStates( input::PlatformKey{}, frame.now );
  events_.ProcessEvents();
  const AppResult result = app_->Iterate( frame );
  LogConfigMessages();
  if ( result == AppResult::Continue ) render_->Render();
  return result;
}

void SDLAppRunner::LogConfigMessages() {
  for ( const std::string & message : render_->TakeConfigMessages() )
    SDL_LogWarn( SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str() );
  for ( const std::string & message : input_.TakeConfigMessages() )
    SDL_LogWarn( SDL_LOG_CATEGORY_APPLICATION, "%s", message.c_str() );
}

}

namespace {

/// Runs a callback's work and returns its result, or SDL_APP_FAILURE if it throws. Exceptions must not cross into SDL.
/// Without exceptions there is nothing to catch: util::Fail() has already printed its message and aborted.
template <class Work>
SDL_AppResult Guard( Work && work ) noexcept {
#if __cpp_exceptions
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
#else
  return work();
#endif
}

/// Returns SDL's equivalent of an app's result. Values outside AppResult are failures.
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

/// Returns the runner SDL_AppInit() stored as appstate.
[[nodiscard]] skye::sdl::SDLAppRunner & RunnerOf( void * appstate ) noexcept {
  return *static_cast<skye::sdl::SDLAppRunner *>( appstate );
}

}

SDL_AppResult SDL_AppInit( void ** appstate, int argc, char * argv[] ) {
  return Guard( [&] {
    // SDL keeps appstate as an opaque pointer until SDL_AppQuit(), which takes ownership back and deletes it.
    *appstate = std::make_unique<skye::sdl::SDLAppRunner>( std::span<char * const>{ argv, static_cast<size_t>( argc ) } ).release();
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
  // Null if SDL_AppInit() failed. Taking ownership here destroys the app, then the engine services in reverse order of
  // creation, as the function returns.
  const auto runner = std::unique_ptr<skye::sdl::SDLAppRunner>{ static_cast<skye::sdl::SDLAppRunner *>( appstate ) };
}
