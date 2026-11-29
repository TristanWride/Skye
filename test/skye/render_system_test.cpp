#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/RenderSystem.hpp"
#include "skye/gfx/Renderer2D.hpp"
#include "skye/testing/MockRenderer2D.hpp"
#include "skye/testing/MockWindowManager.hpp"
#include "skye/window/WindowManager.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <tuple>
#include <vector>

namespace {

using skye::EntityID;
using skye::EntityRegistry;
using skye::WindowID;
using skye::gfx::Camera2D;
using skye::gfx::ColourRect;
using skye::gfx::QuadInstance;
using skye::gfx::RenderSystem;
using skye::gfx::Transform2D;
using skye::gfx::View2D;
using skye::testing::MockRenderer2D;
using skye::testing::MockWindowManager;
using skye::util::Failure;
using skye::window::WindowDesc;

class RenderSystemTest : public ::testing::Test {
protected:
  EntityRegistry    registry;
  MockRenderer2D    renderer;
  MockWindowManager windows;
  RenderSystem      render{ registry, renderer, windows };
  WindowID          window = windows.OpenWindow( WindowDesc{ .title = "Main" } );

  // Creates an entity with a Transform2D and a ColourRect.
  EntityID AddRect( Transform2D transform, ColourRect rect ) {
    const EntityID entity = registry.CreateEntity();
    render.AddComponent( entity, transform );
    render.AddComponent( entity, rect );
    return entity;
  }

  // Creates an entity with a Camera2D.
  EntityID AddCamera( Camera2D camera ) {
    const EntityID entity = registry.CreateEntity();
    render.AddComponent( entity, camera );
    return entity;
  }

  // Returns the colours of the latest frame's first Render() call, which tests use to tell quads apart.
  std::vector<std::array<float, 4>> LastColours() const {
    auto colours = std::vector<std::array<float, 4>>{};
    for ( const QuadInstance & quad : renderer.LastFrame()[0].quads )
      colours.push_back( quad.colour );
    return colours;
  }
};

// A colour that names a quad in sorting tests.
constexpr std::array<float, 4> Colour( float id ) {
  return std::array<float, 4>{ id, 0, 0, 1 };
}

}

TEST_F( RenderSystemTest, StoresComponents ) {
  const EntityID entity = registry.CreateEntity();
  EXPECT_FALSE( render.HasComponent<Transform2D>( entity ) );

  render.AddComponent( entity, Transform2D{ .position = { 1, 2 }, .rotation = 0.5f } );
  render.AddComponent( entity, ColourRect{ .size = { 3, 4 }, .layer = 2 } );
  EXPECT_TRUE( render.HasComponent<Transform2D>( entity ) );
  EXPECT_TRUE( render.HasComponent<ColourRect>( entity ) );
  EXPECT_FALSE( render.HasComponent<Camera2D>( entity ) );
  EXPECT_EQ( render.GetComponent<Transform2D>( entity ), ( Transform2D{ .position = { 1, 2 }, .rotation = 0.5f } ) );

  render.GetComponent<ColourRect>( entity ).layer = 7;
  const RenderSystem & constRender                = render;
  EXPECT_EQ( constRender.GetComponent<ColourRect>( entity ).layer, 7 );

  render.RemoveComponent<ColourRect>( entity );
  EXPECT_FALSE( render.HasComponent<ColourRect>( entity ) );
  EXPECT_THROW( render.RemoveComponent<ColourRect>( entity ), Failure );
  EXPECT_THROW( render.AddComponent( entity, Transform2D{} ), Failure );

  registry.DestroyEntity( entity );
  const EntityID other = registry.CreateEntity();
  EXPECT_FALSE( render.HasComponent<Transform2D>( other ) );
}

TEST_F( RenderSystemTest, ComponentDefaults ) {
  EXPECT_EQ( ColourRect{}.size, ( std::array<float, 2>{ 1, 1 } ) );
  EXPECT_EQ( ColourRect{}.colour, ( std::array<float, 4>{ 1, 1, 1, 1 } ) );
  EXPECT_EQ( ColourRect{}.layer, 0 );
  EXPECT_EQ( Camera2D{}.zoom, 1.0f );
  EXPECT_EQ( Camera2D{}.clearColour, ( std::array<float, 4>{ 0, 0, 0, 1 } ) );
}

TEST_F( RenderSystemTest, GathersQuadsWithTheirData ) {
  AddCamera( Camera2D{ .window = window } );
  AddRect( Transform2D{ .position = { 1, 2 }, .rotation = 0.25f }, ColourRect{ .size = { 3, 4 }, .colour = { 0.1f, 0.2f, 0.3f, 0.4f } } );

  render.Render();

  ASSERT_EQ( renderer.FrameCount(), 1u );
  ASSERT_EQ( renderer.LastFrame().size(), 1u );
  EXPECT_EQ( renderer.LastFrame()[0].quads, ( std::vector<QuadInstance>{ QuadInstance{ .position = { 1, 2 }, .size = { 3, 4 }, .colour = { 0.1f, 0.2f, 0.3f, 0.4f }, .rotation = 0.25f } } ) );
}

TEST_F( RenderSystemTest, PassesTheCameraAsTheView ) {
  AddCamera( Camera2D{ .window = window, .position = { 5, -6 }, .zoom = 32, .clearColour = { 0.5f, 0.6f, 0.7f, 1 } } );

  render.Render();

  ASSERT_EQ( renderer.LastFrame().size(), 1u );
  EXPECT_EQ( renderer.LastFrame()[0].window, window );
  EXPECT_EQ( renderer.LastFrame()[0].view, ( View2D{ .position = { 5, -6 }, .zoom = 32, .clearColour = { 0.5f, 0.6f, 0.7f, 1 } } ) );
  EXPECT_TRUE( renderer.LastFrame()[0].quads.empty() );
}

TEST_F( RenderSystemTest, ReadsComponentChangesEachFrame ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID entity = AddRect( Transform2D{}, ColourRect{} );

  render.Render();
  render.GetComponent<Transform2D>( entity ).position = { 9, 8 };
  render.Render();

  ASSERT_EQ( renderer.FrameCount(), 2u );
  EXPECT_EQ( renderer.Frame( 0 )[0].quads[0].position, ( std::array<float, 2>{ 0, 0 } ) );
  EXPECT_EQ( renderer.Frame( 1 )[0].quads[0].position, ( std::array<float, 2>{ 9, 8 } ) );
}

TEST_F( RenderSystemTest, SortsByLayerThenEntityIndex ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID a = AddRect( Transform2D{}, ColourRect{ .colour = Colour( 1 ), .layer = 2 } );
  AddRect( Transform2D{}, ColourRect{ .colour = Colour( 2 ), .layer = -1 } );
  AddRect( Transform2D{}, ColourRect{ .colour = Colour( 3 ), .layer = 2 } );
  AddRect( Transform2D{}, ColourRect{ .colour = Colour( 4 ), .layer = 0 } );
  AddRect( Transform2D{}, ColourRect{ .colour = Colour( 5 ), .layer = -1 } );

  render.Render();
  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ), Colour( 5 ), Colour( 4 ), Colour( 1 ), Colour( 3 ) } ) );

  // Removing and re-adding a component reorders the registry's sets but not the draw order.
  render.RemoveComponent<ColourRect>( a );
  render.AddComponent( a, ColourRect{ .colour = Colour( 1 ), .layer = 2 } );
  render.Render();
  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ), Colour( 5 ), Colour( 4 ), Colour( 1 ), Colour( 3 ) } ) );
}

TEST_F( RenderSystemTest, RendersEachCameraIntoItsWindow ) {
  const WindowID second = windows.OpenWindow( WindowDesc{ .title = "Second" } );
  AddCamera( Camera2D{ .window = window, .zoom = 1 } );
  AddCamera( Camera2D{ .window = second, .zoom = 2 } );
  AddCamera( Camera2D{ .window = window, .zoom = 3 } );
  AddRect( Transform2D{}, ColourRect{ .colour = Colour( 1 ) } );

  render.Render();

  const std::span<const MockRenderer2D::RenderCall> calls = renderer.LastFrame();
  ASSERT_EQ( calls.size(), 3u );
  EXPECT_EQ( calls[0].window, window );
  EXPECT_EQ( calls[0].view.zoom, 1.0f );
  EXPECT_EQ( calls[1].window, second );
  EXPECT_EQ( calls[1].view.zoom, 2.0f );
  EXPECT_EQ( calls[2].window, window );
  EXPECT_EQ( calls[2].view.zoom, 3.0f );
  for ( const MockRenderer2D::RenderCall & call : calls )
    EXPECT_EQ( call.quads.size(), 1u );
}

TEST_F( RenderSystemTest, RendersNothingIntoWindowsWithoutACamera ) {
  std::ignore = windows.OpenWindow( WindowDesc{ .title = "No camera" } );
  AddRect( Transform2D{}, ColourRect{} );

  render.Render();

  EXPECT_EQ( renderer.FrameCount(), 1u );
  EXPECT_TRUE( renderer.LastFrame().empty() );
  EXPECT_FALSE( renderer.InFrame() );
}

TEST_F( RenderSystemTest, SkipsCamerasOfClosedWindows ) {
  const WindowID closed = windows.OpenWindow( WindowDesc{ .title = "Closed" } );
  AddCamera( Camera2D{ .window = closed } );
  AddCamera( Camera2D{} ); // Window 0, never open.
  AddCamera( Camera2D{ .window = window } );
  windows.CloseWindow( closed );

  render.Render();

  ASSERT_EQ( renderer.LastFrame().size(), 1u );
  EXPECT_EQ( renderer.LastFrame()[0].window, window );
}

TEST_F( RenderSystemTest, SkipsEntitiesMissingAComponent ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID transformOnly = registry.CreateEntity();
  render.AddComponent( transformOnly, Transform2D{} );
  const EntityID rectOnly = registry.CreateEntity();
  render.AddComponent( rectOnly, ColourRect{ .colour = Colour( 1 ) } );
  AddRect( Transform2D{}, ColourRect{ .colour = Colour( 2 ) } );

  render.Render();

  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ) } ) );
}

TEST_F( RenderSystemTest, SkipsDestroyedEntities ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID destroyed = AddRect( Transform2D{}, ColourRect{ .colour = Colour( 1 ) } );
  AddRect( Transform2D{}, ColourRect{ .colour = Colour( 2 ) } );
  registry.DestroyEntity( destroyed );

  render.Render();

  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ) } ) );
}

TEST_F( RenderSystemTest, ReusesTheQuadArrayAcrossFrames ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID removed = AddRect( Transform2D{}, ColourRect{} );
  AddRect( Transform2D{}, ColourRect{} );
  AddRect( Transform2D{}, ColourRect{} );

  render.Render();
  registry.DestroyEntity( removed );
  render.Render();

  ASSERT_EQ( renderer.FrameCount(), 2u );
  EXPECT_EQ( renderer.Frame( 1 )[0].quads.size(), 2u );
  EXPECT_EQ( renderer.Frame( 1 )[0].data, renderer.Frame( 0 )[0].data );
}

TEST_F( RenderSystemTest, FailsIfAComponentTypeIsTaken ) {
  EXPECT_THROW( ( RenderSystem{ registry, renderer, windows } ), Failure );
}
