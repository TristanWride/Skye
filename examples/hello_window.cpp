// The smallest Skye app: opens one window, draws a rectangle in it and runs until the window is closed or the
// application is asked to quit.
// Skye's SDL runner (skye::sdl_main) supplies main() and the main loop; the game only defines skye::CreateApp().

#include "skye/App.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/RenderSystem.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/window/WindowManager.hpp"

#include <memory>
#include <span>

namespace {

// Notes when the user asks to close the window or to quit.
class CloseComponent final : public skye::input::InputComponent {
private:
  skye::WindowID window_;
  bool &         closing_;

public:
  explicit CloseComponent( skye::WindowID window, bool & closing )
    : window_{ window }
    , closing_{ closing } {}

  skye::input::InputHandlerResult OnInputEvent( skye::EntityID, const skye::input::InputEvent & event, skye::input::InputSystem & input ) override {
    if ( event.input == input.Quit() || ( event.input == input.WindowCloseRequested() && event.window == window_ ) )
      closing_ = true;
    return skye::input::InputHandlerResult::Continue;
  }
};

class HelloWindow final : public skye::App {
private:
  skye::AppContext & context_;
  skye::WindowID     window_;
  skye::EntityID     entity_;
  bool               closing_{ false };

public:
  explicit HelloWindow( skye::AppContext & context )
    : context_{ context }
    , window_{ context.windows.OpenWindow( skye::window::WindowDesc{ .title = "Skye: hello window" } ) }
    , entity_{ context.registry.CreateEntity() } {
    skye::input::InputSystem & input = context_.input;
    input.AddComponent( input.CreateLayer(), entity_, std::make_unique<CloseComponent>( window_, closing_ ), { input.Quit(), input.WindowCloseRequested() } );

    // One entity is the camera (100 window coordinates per world unit) and the rectangle it shows.
    skye::gfx::RenderSystem & render = context_.render;
    render.AddComponent( entity_, skye::gfx::Camera2D{ .window = window_, .zoom = 100, .clearColour = { 0.1f, 0.1f, 0.15f, 1 } } );
    render.AddComponent( entity_, skye::gfx::Transform2D{ .rotation = 0.3f } );
    render.AddComponent( entity_, skye::gfx::ColourRect{ .size = { 3, 2 }, .colour = { 0.9f, 0.5f, 0.2f, 1 } } );
  }

  ~HelloWindow() override {
    context_.registry.DestroyEntity( entity_ );
    context_.windows.CloseWindow( window_ );
  }

  skye::AppResult Iterate() override {
    return closing_ ? skye::AppResult::Success : skye::AppResult::Continue;
  }
};

}

std::unique_ptr<skye::App> skye::CreateApp( AppContext & context, std::span<char * const> ) {
  return std::make_unique<HelloWindow>( context );
}
