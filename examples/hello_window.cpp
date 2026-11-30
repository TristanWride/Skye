// The smallest Skye app: opens one window, draws a rectangle and a triangle in it and runs until the window is closed
// or the application is asked to quit.
// Skye's SDL runner (skye::sdl_main) supplies main() and the main loop; the game only defines skye::CreateApp().

#include "skye/App.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/RenderSystem2D.hpp"
#include "skye/input/InputEvent.hpp"
#include "skye/input/InputSystem.hpp"
#include "skye/window/WindowManager.hpp"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>

namespace {

// A unit square centred on the origin: bottom-left, bottom-right, top-left, top-right, as two counter-clockwise
// triangles. Scaled by an entity's Transform2D, it draws rectangles of any size.
constexpr std::array<std::array<float, 2>, 4> SQUARE_POSITIONS = { { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { -0.5f, 0.5f }, { 0.5f, 0.5f } } };
constexpr std::array<uint32_t, 6>             SQUARE_INDICES   = { 0, 1, 2, 2, 1, 3 };

// A counter-clockwise triangle pointing up.
constexpr std::array<std::array<float, 2>, 3> TRIANGLE_POSITIONS = { { { 0, 1 }, { -1, -1 }, { 1, -1 } } };
constexpr std::array<uint32_t, 3>             TRIANGLE_INDICES   = { 0, 1, 2 };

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
  skye::gfx::MeshID  square_;
  skye::gfx::MeshID  triangle_;
  skye::EntityID     camera_;
  skye::EntityID     rectangle_;
  skye::EntityID     arrow_;
  bool               closing_{ false };

public:
  explicit HelloWindow( skye::AppContext & context )
    : context_{ context }
    , window_{ context.windows.OpenWindow( skye::window::WindowDesc{ .title = "Skye: hello window" } ) }
    , square_{ context.render.CreateMesh( SQUARE_POSITIONS, SQUARE_INDICES ) }
    , triangle_{ context.render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES ) }
    , camera_{ context.registry.CreateEntity() }
    , rectangle_{ context.registry.CreateEntity() }
    , arrow_{ context.registry.CreateEntity() } {
    skye::input::InputSystem & input = context_.input;
    input.AddComponent( input.CreateLayer(), camera_, std::make_unique<CloseComponent>( window_, closing_ ), { input.Quit(), input.WindowCloseRequested() } );

    // The camera shows 100 window coordinates per world unit. The rectangle is the square scaled to 3 x 2; the
    // triangle is drawn over it, on a higher layer.
    skye::gfx::RenderSystem2D & render = context_.render;
    render.AddComponent( camera_, skye::gfx::Camera2D{ .window = window_, .zoom = 100, .clearColour = { 0.1f, 0.1f, 0.15f, 1 } } );
    render.AddComponent( rectangle_, skye::gfx::Transform2D{ .scale = { 3, 2 }, .rotation = 0.3f } );
    render.AddComponent( rectangle_, skye::gfx::Mesh2D{ .mesh = square_, .colour = { 0.9f, 0.5f, 0.2f, 1 } } );
    render.AddComponent( arrow_, skye::gfx::Transform2D{ .position = { 0.5f, 0.25f }, .scale = { 0.5f, 0.5f }, .rotation = -0.4f } );
    render.AddComponent( arrow_, skye::gfx::Mesh2D{ .mesh = triangle_, .colour = { 0.2f, 0.6f, 0.9f, 0.9f }, .layer = 1 } );
  }

  ~HelloWindow() override {
    for ( const skye::EntityID entity : { camera_, rectangle_, arrow_ } )
      context_.registry.DestroyEntity( entity );
    context_.render.DestroyMesh( square_ );
    context_.render.DestroyMesh( triangle_ );
    context_.windows.CloseWindow( window_ );
  }

  skye::AppResult Iterate( const skye::FrameTime & ) override {
    return closing_ ? skye::AppResult::Success : skye::AppResult::Continue;
  }
};

}

std::unique_ptr<skye::App> skye::CreateApp( AppContext & context, std::span<char * const> ) {
  return std::make_unique<HelloWindow>( context );
}
