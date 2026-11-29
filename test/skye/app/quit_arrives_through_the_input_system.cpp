#include "app_test.hpp"
#include "skye/App.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/Event.hpp"
#include "skye/WindowID.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/window/WindowManager.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

// Pushes SDL_EVENT_QUIT on the first frame and succeeds once it has arrived through the input system, and an event
// queued by the input handler through the event queue, by the second.

namespace {

using skye::App;
using skye::AppContext;
using skye::AppResult;
using skye::EntityID;
using skye::EventListener;
using skye::WindowID;
using skye::app_test::Fail;
using skye::input::InputComponent;
using skye::input::InputEvent;
using skye::input::InputHandlerResult;
using skye::input::InputSystem;
using skye::window::WindowDesc;

// Queued by the Quit input's handler, to check that the runner delivers queued events before Iterate().
struct QuitHandled {
  uint32_t frame = 0;
};

// Records the frame in which the Quit input arrived and queues a QuitHandled.
class QuitComponent final : public InputComponent {
private:
  skye::EventSystem &       events_;
  const uint32_t &          frame_;
  std::optional<uint32_t> & quitFrame_;

public:
  explicit QuitComponent( skye::EventSystem & events, const uint32_t & frame, std::optional<uint32_t> & quitFrame )
    : events_{ events }
    , frame_{ frame }
    , quitFrame_{ quitFrame } {}

  InputHandlerResult OnInputEvent( EntityID, const InputEvent &, InputSystem & ) override {
    quitFrame_ = frame_;
    events_.Queue( QuitHandled{ frame_ } );
    return InputHandlerResult::Continue;
  }
};

// Frames count from 1; events arriving before the first frame count as frame 0.
class QuitApp final : public App, public EventListener<QuitHandled> {
private:
  AppContext &            context_;
  WindowID                window_;
  EntityID                entity_;
  uint32_t                frame_{ 0 }; // Frames run so far.
  std::optional<uint32_t> quitFrame_;  // The frame after which Quit arrived.
  bool                    quitHandled_{ false };

public:
  explicit QuitApp( AppContext & context )
    : context_{ context }
    , window_{ context.windows.OpenWindow( WindowDesc{ .title = "sdl_app_test" } ) }
    , entity_{ context.registry.CreateEntity() } {
    context_.events.Subscribe<QuitHandled>( *this );
    InputSystem & input = context_.input;
    input.AddComponent( input.CreateLayer(), entity_, std::make_unique<QuitComponent>( context_.events, frame_, quitFrame_ ), { input.Quit() } );
  }

  ~QuitApp() override {
    context_.events.Unsubscribe<QuitHandled>( *this );
    context_.registry.DestroyEntity( entity_ );
  }

  AppResult Iterate( const skye::FrameTime & ) override {
    ++frame_;
    if ( frame_ == 1 ) {
      if ( quitFrame_ || quitHandled_ ) return Fail( "Quit arrived before it was pushed" );

      auto event = SDL_Event{};
      event.type = SDL_EVENT_QUIT;
      if ( !SDL_PushEvent( &event ) ) return Fail( SDL_GetError() );
      return AppResult::Continue;
    }

    // SDL hands queued events to the runner before the next frame, and the runner delivers the event queue before
    // Iterate(), so both arrive by the second frame.
    if ( quitFrame_ != 1u ) return Fail( "Quit did not arrive through the input system between the first and second frames" );
    if ( !quitHandled_ ) return Fail( "The event queued by the input handler was not delivered before Iterate()" );
    if ( !context_.windows.IsOpen( window_ ) ) return Fail( "The window closed" );
    return AppResult::Success;
  }

  void OnEvent( const QuitHandled & event ) override {
    if ( event.frame == 1 ) quitHandled_ = true;
  }
};

}

std::unique_ptr<App> skye::CreateApp( AppContext & context, std::span<char * const> ) {
  if ( !app_test::UsesOffscreenDriver() ) return nullptr;
  return std::make_unique<QuitApp>( context );
}
