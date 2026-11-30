#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/IDConfig.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/RenderSystem2D.hpp"
#include "skye/gfx/RenderTarget2D.hpp"
#include "skye/testing/ExpectFailure.hpp"
#include "skye/testing/MockRenderSystem2D.hpp"
#include "skye/testing/MockWindowManager.hpp"
#include "skye/testing/TestMeshes.hpp"
#include "skye/window/WindowManager.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace {

using skye::EntityID;
using skye::EntityRegistry;
using skye::WindowID;
using skye::gfx::Camera2D;
using skye::gfx::IsOpaque;
using skye::gfx::Mesh2D;
using skye::gfx::MeshID;
using skye::gfx::MeshIDAllocator;
using skye::gfx::MeshInstance;
using skye::gfx::RenderSystem2D;
using skye::gfx::Transform2D;
using skye::gfx::View2D;
using skye::testing::MockRenderSystem2D;
using skye::testing::MockWindowManager;
using skye::testing::SQUARE_INDICES;
using skye::testing::SQUARE_POSITIONS;
using skye::testing::TRIANGLE_INDICES;
using skye::testing::TRIANGLE_POSITIONS;
using skye::window::WindowDesc;

// Returns the mock's record of a mesh made from the geometry.
template <size_t Vertices, size_t Indices>
MockRenderSystem2D::Mesh ExpectedMesh( const std::array<std::array<float, 2>, Vertices> & positions, const std::array<uint32_t, Indices> & indices ) {
  return { .positions = { positions.begin(), positions.end() }, .indices = { indices.begin(), indices.end() } };
}

class RenderSystem2DTest : public ::testing::Test {
protected:
  EntityRegistry     registry;
  MockWindowManager  windows;
  MockRenderSystem2D renderSystem{ registry, windows }; // The system under test, recording what it draws.
  RenderSystem2D &   render = renderSystem;
  WindowID           window = windows.OpenWindow( WindowDesc{ .title = "Main" } );
  MeshID             square = render.CreateMesh( SQUARE_POSITIONS, SQUARE_INDICES );

  // Creates an entity with a Transform2D and a Mesh2D.
  EntityID AddMesh( Transform2D transform, Mesh2D mesh ) {
    const EntityID entity = registry.CreateEntity();
    render.AddComponent( entity, transform );
    render.AddComponent( entity, mesh );
    return entity;
  }

  // Creates an entity with a Camera2D.
  EntityID AddCamera( Camera2D camera ) {
    const EntityID entity = registry.CreateEntity();
    render.AddComponent( entity, camera );
    return entity;
  }

  // Returns the colours of the latest frame's first Render() call, which tests use to tell instances apart.
  std::vector<std::array<float, 4>> LastColours() const {
    auto colours = std::vector<std::array<float, 4>>{};
    for ( const MeshInstance & instance : renderSystem.LastFrame()[0].instances )
      colours.push_back( instance.colour );
    return colours;
  }
};

// A colour that names an instance in sorting tests.
constexpr std::array<float, 4> Colour( float id ) {
  return std::array<float, 4>{ id, 0, 0, 1 };
}

}

TEST_F( RenderSystem2DTest, StoresComponents ) {
  const EntityID entity = registry.CreateEntity();
  EXPECT_FALSE( render.HasComponent<Transform2D>( entity ) );

  render.AddComponent( entity, Transform2D{ .position = { 1, 2 }, .scale = { 3, 4 }, .rotation = 0.5f } );
  render.AddComponent( entity, Mesh2D{ .mesh = square, .layer = 2 } );
  EXPECT_TRUE( render.HasComponent<Transform2D>( entity ) );
  EXPECT_TRUE( render.HasComponent<Mesh2D>( entity ) );
  EXPECT_FALSE( render.HasComponent<Camera2D>( entity ) );
  EXPECT_EQ( render.GetComponent<Transform2D>( entity ), ( Transform2D{ .position = { 1, 2 }, .scale = { 3, 4 }, .rotation = 0.5f } ) );

  render.GetComponent<Mesh2D>( entity ).layer = 7;
  const RenderSystem2D & constRender          = render;
  EXPECT_EQ( constRender.GetComponent<Mesh2D>( entity ).layer, 7 );

  render.RemoveComponent<Mesh2D>( entity );
  EXPECT_FALSE( render.HasComponent<Mesh2D>( entity ) );
  EXPECT_FAILURE( render.RemoveComponent<Mesh2D>( entity ) );
  EXPECT_FAILURE( render.AddComponent( entity, Transform2D{} ) );

  registry.DestroyEntity( entity );
  const EntityID other = registry.CreateEntity();
  EXPECT_FALSE( render.HasComponent<Transform2D>( other ) );
}

TEST_F( RenderSystem2DTest, ComponentDefaults ) {
  EXPECT_EQ( Transform2D{}.scale, ( std::array<float, 2>{ 1, 1 } ) );
  EXPECT_EQ( Transform2D{}.rotation, 0.0f );
  EXPECT_EQ( Mesh2D{}.mesh, 0u );
  EXPECT_EQ( Mesh2D{}.colour, ( std::array<float, 4>{ 1, 1, 1, 1 } ) );
  EXPECT_EQ( Mesh2D{}.layer, 0 );
  EXPECT_EQ( Camera2D{}.zoom, 1.0f );
  EXPECT_EQ( Camera2D{}.clearColour, ( std::array<float, 4>{ 0, 0, 0, 1 } ) );
}

TEST_F( RenderSystem2DTest, ForwardsMeshCreationWithItsGeometry ) {
  const MeshID triangle = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );

  EXPECT_NE( square, 0u );
  EXPECT_NE( triangle, square );
  EXPECT_TRUE( render.IsMeshAlive( square ) );
  EXPECT_TRUE( render.IsMeshAlive( triangle ) );
  ASSERT_EQ( renderSystem.MeshCount(), 2u );
  EXPECT_EQ( renderSystem.MeshOf( square ), ExpectedMesh( SQUARE_POSITIONS, SQUARE_INDICES ) );
  EXPECT_EQ( renderSystem.MeshOf( triangle ), ExpectedMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES ) );
}

TEST_F( RenderSystem2DTest, ForwardsMeshDestruction ) {
  render.DestroyMesh( square );

  EXPECT_FALSE( render.IsMeshAlive( square ) );
  EXPECT_FALSE( renderSystem.HasMesh( square ) );
  EXPECT_EQ( renderSystem.MeshCount(), 0u );
}

TEST_F( RenderSystem2DTest, RejectsInvalidGeometry ) {
  const auto none     = std::vector<std::array<float, 2>>{};
  const auto noIndex  = std::vector<uint32_t>{};
  const auto partial  = std::vector<uint32_t>{ 0, 1, 2, 0 };
  const auto outRange = std::vector<uint32_t>{ 0, 1, 3 };

  EXPECT_FAILURE( render.CreateMesh( none, TRIANGLE_INDICES ) );
  EXPECT_FAILURE( render.CreateMesh( TRIANGLE_POSITIONS, noIndex ) );
  EXPECT_FAILURE( render.CreateMesh( TRIANGLE_POSITIONS, partial ) );
  EXPECT_FAILURE( render.CreateMesh( TRIANGLE_POSITIONS, outRange ) );

  // Nothing reached the render system, and no ID was used up.
  EXPECT_EQ( renderSystem.MeshCount(), 1u );
  const MeshID next = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  EXPECT_EQ( MeshIDAllocator::IndexOf( next ), MeshIDAllocator::IndexOf( square ) + 1 );
}

TEST_F( RenderSystem2DTest, RejectsDeadAndStaleMeshIDs ) {
  EXPECT_FAILURE( render.DestroyMesh( 0 ) );
  EXPECT_FAILURE( render.DestroyMesh( square + 1 ) ); // Never created.

  render.DestroyMesh( square );
  EXPECT_FAILURE( render.DestroyMesh( square ) );

  // The new mesh reuses the slot (see CheckIDFailsForDeadAndStaleMeshes for what that means for the old ID).
  const MeshID reused = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  EXPECT_EQ( MeshIDAllocator::IndexOf( reused ), MeshIDAllocator::IndexOf( square ) );
  EXPECT_TRUE( renderSystem.HasMesh( reused ) );
}

TEST_F( RenderSystem2DTest, CheckIDFailsForDeadAndStaleMeshes ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  EXPECT_NO_THROW( render.CheckID( square ) );
  EXPECT_FAILURE( render.CheckID( 0 ) );
  EXPECT_FAILURE( render.CheckID( square + 1 ) ); // Never created.

  render.DestroyMesh( square );
  EXPECT_FAILURE( render.CheckID( square ) );

  const MeshID reused = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  ASSERT_EQ( MeshIDAllocator::IndexOf( reused ), MeshIDAllocator::IndexOf( square ) );
  EXPECT_NO_THROW( render.CheckID( reused ) );
  EXPECT_FAILURE( render.CheckID( square ) );
}

TEST_F( RenderSystem2DTest, GathersInstancesWithTheirData ) {
  const MeshID triangle = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{ .position = { 1, 2 }, .scale = { 3, 4 }, .rotation = 0.25f }, Mesh2D{ .mesh = square, .colour = { 0.1f, 0.2f, 0.3f, 0.4f } } );
  AddMesh( Transform2D{ .position = { -1, 0 } }, Mesh2D{ .mesh = triangle } );

  render.Render();

  ASSERT_EQ( renderSystem.FrameCount(), 1u );
  ASSERT_EQ( renderSystem.LastFrame().size(), 1u );
  EXPECT_EQ( renderSystem.LastFrame()[0].instances, ( std::vector<MeshInstance>{
                                                      MeshInstance{ .position = { 1, 2 }, .scale = { 3, 4 }, .colour = { 0.1f, 0.2f, 0.3f, 0.4f }, .rotation = 0.25f, .mesh = square },
                                                      MeshInstance{ .position = { -1, 0 }, .scale = { 1, 1 }, .colour = { 1, 1, 1, 1 }, .rotation = 0, .mesh = triangle },
                                                    } ) );
}

TEST_F( RenderSystem2DTest, PassesTheCameraAsTheView ) {
  AddCamera( Camera2D{ .window = window, .position = { 5, -6 }, .zoom = 32, .clearColour = { 0.5f, 0.6f, 0.7f, 1 } } );

  render.Render();

  ASSERT_EQ( renderSystem.LastFrame().size(), 1u );
  EXPECT_EQ( renderSystem.LastFrame()[0].window, window );
  EXPECT_EQ( renderSystem.LastFrame()[0].view, ( View2D{ .position = { 5, -6 }, .zoom = 32, .clearColour = { 0.5f, 0.6f, 0.7f, 1 } } ) );
  EXPECT_TRUE( renderSystem.LastFrame()[0].instances.empty() );
}

TEST_F( RenderSystem2DTest, ReadsComponentChangesEachFrame ) {
  const MeshID triangle = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  AddCamera( Camera2D{ .window = window } );
  const EntityID entity = AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );

  render.Render();
  render.GetComponent<Transform2D>( entity ).position = { 9, 8 };
  render.GetComponent<Mesh2D>( entity ).mesh          = triangle;
  render.Render();

  ASSERT_EQ( renderSystem.FrameCount(), 2u );
  EXPECT_EQ( renderSystem.Frame( 0 )[0].instances[0].position, ( std::array<float, 2>{ 0, 0 } ) );
  EXPECT_EQ( renderSystem.Frame( 0 )[0].instances[0].mesh, square );
  EXPECT_EQ( renderSystem.Frame( 1 )[0].instances[0].position, ( std::array<float, 2>{ 9, 8 } ) );
  EXPECT_EQ( renderSystem.Frame( 1 )[0].instances[0].mesh, triangle );
}

TEST_F( RenderSystem2DTest, SortsByLayerThenEntityIndex ) {
  const MeshID triangle = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  AddCamera( Camera2D{ .window = window } );
  const EntityID a = AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ), .layer = 2 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = triangle, .colour = Colour( 2 ), .layer = -1 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = triangle, .colour = Colour( 3 ), .layer = 2 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 4 ), .layer = 0 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 5 ), .layer = -1 } );

  render.Render();
  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ), Colour( 5 ), Colour( 4 ), Colour( 1 ), Colour( 3 ) } ) );

  // Removing and re-adding a component reorders the registry's sets but not the draw order.
  render.RemoveComponent<Mesh2D>( a );
  render.AddComponent( a, Mesh2D{ .mesh = square, .colour = Colour( 1 ), .layer = 2 } );
  render.Render();
  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ), Colour( 5 ), Colour( 4 ), Colour( 1 ), Colour( 3 ) } ) );
}

TEST_F( RenderSystem2DTest, ClassifiesInstancesAsOpaqueUnlessAlphaIsBelowOne ) {
  const auto withAlpha = []( float alpha ) { return MeshInstance{ .colour = { 1, 1, 1, alpha } }; };

  EXPECT_TRUE( IsOpaque( withAlpha( 1 ) ) );
  EXPECT_TRUE( IsOpaque( withAlpha( 2 ) ) );
  EXPECT_TRUE( IsOpaque( withAlpha( std::numeric_limits<float>::quiet_NaN() ) ) );
  EXPECT_FALSE( IsOpaque( withAlpha( 0.999f ) ) );
  EXPECT_FALSE( IsOpaque( withAlpha( 0.5f ) ) );
  EXPECT_FALSE( IsOpaque( withAlpha( 0 ) ) );
  EXPECT_FALSE( IsOpaque( withAlpha( -1 ) ) );
  EXPECT_TRUE( IsOpaque( MeshInstance{ .colour = Mesh2D{}.colour } ) ); // Mesh2D's default colour.
}

TEST_F( RenderSystem2DTest, OrdersOpaqueAndTranslucentInstancesTogether ) {
  // The render system draws opaque instances out of order and derives depth from this order, so opacity must not move them.
  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = { 1, 0, 0, 0.5f }, .layer = 1 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = { 2, 0, 0, 1 }, .layer = 0 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = { 3, 0, 0, 1 }, .layer = 1 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = { 4, 0, 0, 0.5f }, .layer = 0 } );

  render.Render();

  EXPECT_EQ( LastColours(), ( std::vector<std::array<float, 4>>{ { 2, 0, 0, 1 }, { 4, 0, 0, 0.5f }, { 1, 0, 0, 0.5f }, { 3, 0, 0, 1 } } ) );
}

TEST_F( RenderSystem2DTest, RanksSparseLayersWithEntityIndexTieBreaks ) {
  // Layers far apart, at the extremes of int32_t, sort just as close ones do, entity index breaking ties.
  constexpr int32_t LOWEST  = std::numeric_limits<int32_t>::min();
  constexpr int32_t HIGHEST = std::numeric_limits<int32_t>::max();
  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ), .layer = HIGHEST } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 2 ), .layer = 1'000'000 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 3 ), .layer = LOWEST } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 4 ), .layer = HIGHEST } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 5 ), .layer = LOWEST } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 6 ), .layer = -1'000'000 } );

  render.Render();

  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 3 ), Colour( 5 ), Colour( 6 ), Colour( 2 ), Colour( 1 ), Colour( 4 ) } ) );
}

TEST_F( RenderSystem2DTest, RenderFailsForEntitiesOfDestroyedMeshes ) {
  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );
  render.Render();
  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 1 ) } ) );

  // A destroyed mesh still named by an entity is a bug, not something to skip.
  render.DestroyMesh( square );
  EXPECT_FAILURE( render.Render() );
}

TEST_F( RenderSystem2DTest, RenderFailsForEntitiesWithoutAMesh ) {
  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{}, Mesh2D{ .colour = Colour( 3 ) } ); // Mesh 0, never alive.

  EXPECT_FAILURE( render.Render() );
}

TEST_F( RenderSystem2DTest, RenderFailsForEntitiesOfStaleMeshes ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );

  // A new mesh in the destroyed one's slot has a new ID, so the entity that used the old one still fails.
  render.DestroyMesh( square );
  const MeshID reused = render.CreateMesh( SQUARE_POSITIONS, SQUARE_INDICES );
  ASSERT_EQ( MeshIDAllocator::IndexOf( reused ), MeshIDAllocator::IndexOf( square ) );
  EXPECT_FAILURE( render.Render() );
}

TEST_F( RenderSystem2DTest, RendersEachCameraIntoItsWindow ) {
  const WindowID second = windows.OpenWindow( WindowDesc{ .title = "Second" } );
  AddCamera( Camera2D{ .window = window, .zoom = 1 } );
  AddCamera( Camera2D{ .window = second, .zoom = 2 } );
  AddCamera( Camera2D{ .window = window, .zoom = 3 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );

  render.Render();

  const std::span<const MockRenderSystem2D::RenderCall> calls = renderSystem.LastFrame();
  ASSERT_EQ( calls.size(), 3u );
  EXPECT_EQ( calls[0].window, window );
  EXPECT_EQ( calls[0].view.zoom, 1.0f );
  EXPECT_EQ( calls[1].window, second );
  EXPECT_EQ( calls[1].view.zoom, 2.0f );
  EXPECT_EQ( calls[2].window, window );
  EXPECT_EQ( calls[2].view.zoom, 3.0f );
  for ( const MockRenderSystem2D::RenderCall & call : calls )
    EXPECT_EQ( call.instances.size(), 1u );
}

TEST_F( RenderSystem2DTest, RendersNothingIntoWindowsWithoutACamera ) {
  const WindowID noCamera = windows.OpenWindow( WindowDesc{ .title = "No camera" } );
  EXPECT_EQ( windows.Title( noCamera ), "No camera" );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );

  render.Render();

  EXPECT_EQ( renderSystem.FrameCount(), 1u );
  EXPECT_TRUE( renderSystem.LastFrame().empty() );
  EXPECT_FALSE( renderSystem.InFrame() );
}

TEST_F( RenderSystem2DTest, FailsToCloseAWindowThatStillHasACamera ) {
  const WindowID other  = windows.OpenWindow( WindowDesc{ .title = "Other" } );
  const EntityID camera = AddCamera( Camera2D{ .window = other } );

  EXPECT_FAILURE( windows.CloseWindow( other ) );
  EXPECT_TRUE( windows.IsOpen( other ) );

  // Destroying the camera lets go of the target at once, so the window can close, and Render() never sees it.
  registry.DestroyEntity( camera );
  EXPECT_EQ( renderSystem.TargetCount(), 0u );
  windows.CloseWindow( other );

  AddCamera( Camera2D{ .window = window } );
  render.Render();
  ASSERT_EQ( renderSystem.LastFrame().size(), 1u );
  EXPECT_EQ( renderSystem.LastFrame()[0].window, window );
}

TEST_F( RenderSystem2DTest, FailsToAddACameraForAClosedWindow ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Closed windows are only detected when ID generations are enabled.";

  const WindowID closed = windows.OpenWindow( WindowDesc{ .title = "Closed" } );
  windows.CloseWindow( closed );

  const EntityID entity = registry.CreateEntity();
  EXPECT_FAILURE( render.AddComponent( entity, Camera2D{ .window = closed } ) );
  EXPECT_FALSE( render.HasComponent<Camera2D>( entity ) );
  EXPECT_EQ( renderSystem.TargetCount(), 0u );
}

TEST_F( RenderSystem2DTest, FailsToRetargetACameraToAClosedWindow ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Closed windows are only detected when ID generations are enabled.";

  const WindowID closed = windows.OpenWindow( WindowDesc{ .title = "Closed" } );
  windows.CloseWindow( closed );
  const EntityID camera = AddCamera( Camera2D{ .window = window } );

  render.GetComponent<Camera2D>( camera ).window = closed;
  EXPECT_FAILURE( render.Render() );
  EXPECT_FALSE( renderSystem.InFrame() );
}

TEST_F( RenderSystem2DTest, MakesOneTargetPerWindowWithCameras ) {
  const WindowID second = windows.OpenWindow( WindowDesc{ .title = "Second" } );
  EXPECT_EQ( renderSystem.TargetCount(), 0u );

  const EntityID first = AddCamera( Camera2D{ .window = window } );
  EXPECT_EQ( renderSystem.TargetCount(), 1u );
  const EntityID sharing = AddCamera( Camera2D{ .window = window } );
  const EntityID other   = AddCamera( Camera2D{ .window = second } );
  EXPECT_EQ( renderSystem.TargetCount(), 2u );
  EXPECT_EQ( renderSystem.TargetsMade(), 2u );
  EXPECT_NE( renderSystem.TargetFor( window ), nullptr );
  EXPECT_NE( renderSystem.TargetFor( second ), nullptr );

  // The target stays while any camera uses it, and goes with the last one.
  render.RemoveComponent<Camera2D>( first );
  EXPECT_NE( renderSystem.TargetFor( window ), nullptr );
  registry.DestroyEntity( sharing );
  EXPECT_EQ( renderSystem.TargetFor( window ), nullptr );
  EXPECT_NE( renderSystem.TargetFor( second ), nullptr );
  EXPECT_FAILURE( windows.CloseWindow( second ) );
  render.RemoveComponent<Camera2D>( other );
  EXPECT_EQ( renderSystem.TargetCount(), 0u );
  windows.CloseWindow( second );
  windows.CloseWindow( window );
}

TEST_F( RenderSystem2DTest, RendersEachWindowThroughItsOwnTarget ) {
  const WindowID second = windows.OpenWindow( WindowDesc{ .title = "Second" } );
  AddCamera( Camera2D{ .window = window, .zoom = 1 } );
  AddCamera( Camera2D{ .window = second, .zoom = 2 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );

  render.Render();
  render.Render();

  EXPECT_EQ( renderSystem.TargetsMade(), 2u ); // The cached targets are reused, not made again.
  ASSERT_NE( renderSystem.TargetFor( window ), nullptr );
  ASSERT_NE( renderSystem.TargetFor( second ), nullptr );
  EXPECT_EQ( renderSystem.TargetFor( window )->Calls().size(), 2u );
  EXPECT_EQ( renderSystem.TargetFor( second )->Calls().size(), 2u );
  EXPECT_EQ( renderSystem.TargetFor( window )->Calls()[0].view.zoom, 1.0f );
  EXPECT_EQ( renderSystem.TargetFor( second )->Calls()[0].view.zoom, 2.0f );
}

TEST_F( RenderSystem2DTest, ResolvesTheTargetAgainWhenACameraIsRetargeted ) {
  const WindowID second = windows.OpenWindow( WindowDesc{ .title = "Second" } );
  const EntityID camera = AddCamera( Camera2D{ .window = window } );
  render.Render();
  ASSERT_EQ( renderSystem.TargetCount(), 1u );

  render.GetComponent<Camera2D>( camera ).window = second;
  render.Render();

  // The camera moved: the second window got a target and drew, and the first window's target was released.
  EXPECT_EQ( renderSystem.TargetsMade(), 2u );
  EXPECT_EQ( renderSystem.TargetCount(), 1u );
  EXPECT_EQ( renderSystem.TargetFor( window ), nullptr );
  ASSERT_NE( renderSystem.TargetFor( second ), nullptr );
  EXPECT_EQ( renderSystem.TargetFor( second )->Calls().size(), 1u );
  EXPECT_EQ( renderSystem.LastFrame()[0].window, second );
  windows.CloseWindow( window );

  // A camera added for a window that already has a target shares it.
  AddCamera( Camera2D{ .window = second } );
  render.Render();
  EXPECT_EQ( renderSystem.TargetsMade(), 2u );
}

TEST_F( RenderSystem2DTest, DestroysItsTargetsWhenDestroyed ) {
  auto otherRegistry = EntityRegistry{};
  auto leftovers     = MockRenderSystem2D::Leftovers{ .meshes = 99, .targets = 99 };
  auto other         = std::optional<MockRenderSystem2D>{};
  other.emplace( otherRegistry, windows );
  other->ReportLeftoversTo( leftovers );
  const EntityID camera = otherRegistry.CreateEntity();
  other->AddComponent( camera, Camera2D{ .window = window } );
  ASSERT_EQ( other->TargetCount(), 1u );
  ASSERT_TRUE( windows.IsClaimed( window ) );

  other.reset();
  EXPECT_EQ( leftovers.targets, 0u );
  EXPECT_FALSE( windows.IsClaimed( window ) ); // The window can be closed again.
}

TEST_F( RenderSystem2DTest, SkipsEntitiesMissingAComponent ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID transformOnly = registry.CreateEntity();
  render.AddComponent( transformOnly, Transform2D{} );
  const EntityID meshOnly = registry.CreateEntity();
  render.AddComponent( meshOnly, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 2 ) } );

  render.Render();

  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ) } ) );
}

TEST_F( RenderSystem2DTest, SkipsDestroyedEntities ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID destroyed = AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 2 ) } );
  registry.DestroyEntity( destroyed );

  render.Render();

  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ) } ) );
}

TEST_F( RenderSystem2DTest, ReusesTheInstanceArrayAcrossFrames ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID removed = AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );

  render.Render();
  registry.DestroyEntity( removed );
  render.Render();

  ASSERT_EQ( renderSystem.FrameCount(), 2u );
  EXPECT_EQ( renderSystem.Frame( 1 )[0].instances.size(), 2u );
  EXPECT_EQ( renderSystem.Frame( 1 )[0].data, renderSystem.Frame( 0 )[0].data );
}

TEST_F( RenderSystem2DTest, DestroysItsMeshesWhenDestroyed ) {
  auto otherRegistry = EntityRegistry{};
  auto leftovers     = MockRenderSystem2D::Leftovers{ .meshes = 99, .targets = 99 };
  auto other         = std::optional<MockRenderSystem2D>{};
  other.emplace( otherRegistry, windows );
  other->ReportLeftoversTo( leftovers );
  const MeshID kept      = other->CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  const MeshID destroyed = other->CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  other->DestroyMesh( destroyed );
  ASSERT_TRUE( other->HasMesh( kept ) );

  other.reset();
  EXPECT_EQ( leftovers.meshes, 0u );
}

TEST_F( RenderSystem2DTest, FailsIfAComponentTypeIsTaken ) {
  EXPECT_FAILURE( ( MockRenderSystem2D{ registry, windows } ) );
}

TEST_F( RenderSystem2DTest, FailsToDrawAWindowAnotherRenderSystemDraws ) {
  auto           otherRegistry = EntityRegistry{};
  auto           other         = MockRenderSystem2D{ otherRegistry, windows };
  const EntityID camera        = otherRegistry.CreateEntity();
  const EntityID otherCamera   = registry.CreateEntity();
  other.AddComponent( camera, Camera2D{ .window = window } );

  // The window is the other system's: this one makes no target for it, and the camera is not added.
  EXPECT_FAILURE( render.AddComponent( otherCamera, Camera2D{ .window = window } ) );
  EXPECT_FALSE( render.HasComponent<Camera2D>( otherCamera ) );
  EXPECT_EQ( renderSystem.TargetCount(), 0u );
  EXPECT_EQ( renderSystem.TargetsMade(), 0u );
  EXPECT_EQ( other.TargetCount(), 1u );

  // Once the other system lets go of the window, this one can draw it.
  other.RemoveComponent<Camera2D>( camera );
  EXPECT_NO_THROW( render.AddComponent( otherCamera, Camera2D{ .window = window } ) );
  EXPECT_FAILURE( other.AddComponent( camera, Camera2D{ .window = window } ) );
}

TEST_F( RenderSystem2DTest, FailsToRetargetACameraToAWindowAnotherRenderSystemDraws ) {
  auto           otherRegistry = EntityRegistry{};
  auto           other         = MockRenderSystem2D{ otherRegistry, windows };
  const WindowID second        = windows.OpenWindow( WindowDesc{ .title = "Second" } );
  other.AddComponent( otherRegistry.CreateEntity(), Camera2D{ .window = second } );
  const EntityID camera = AddCamera( Camera2D{ .window = window } );

  render.GetComponent<Camera2D>( camera ).window = second;
  EXPECT_FAILURE( render.Render() );
}

TEST_F( RenderSystem2DTest, ClaimsAWindowOnlyWhileItHasATarget ) {
  EXPECT_FALSE( windows.IsClaimed( window ) );
  const EntityID camera = AddCamera( Camera2D{ .window = window } );
  EXPECT_TRUE( windows.IsClaimed( window ) );

  // A second camera shares the claim, and the last one to go releases it.
  const EntityID second = AddCamera( Camera2D{ .window = window } );
  registry.DestroyEntity( camera );
  EXPECT_TRUE( windows.IsClaimed( window ) );
  registry.DestroyEntity( second );
  EXPECT_FALSE( windows.IsClaimed( window ) );
}
