#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/IDConfig.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/RenderSystem.hpp"
#include "skye/gfx/Renderer2D.hpp"
#include "skye/testing/ExpectFailure.hpp"
#include "skye/testing/MockRenderer2D.hpp"
#include "skye/testing/MockWindowManager.hpp"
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
using skye::gfx::RenderSystem;
using skye::gfx::Transform2D;
using skye::gfx::View2D;
using skye::testing::MockRenderer2D;
using skye::testing::MockWindowManager;
using skye::util::Failure;
using skye::window::WindowDesc;

// A unit square centred on the origin, as two triangles.
const auto SQUARE_POSITIONS = std::vector<std::array<float, 2>>{ { -0.5f, -0.5f }, { 0.5f, -0.5f }, { -0.5f, 0.5f }, { 0.5f, 0.5f } };
const auto SQUARE_INDICES   = std::vector<uint32_t>{ 0, 1, 2, 2, 1, 3 };

// One triangle.
const auto TRIANGLE_POSITIONS = std::vector<std::array<float, 2>>{ { 0, 1 }, { -1, -1 }, { 1, -1 } };
const auto TRIANGLE_INDICES   = std::vector<uint32_t>{ 0, 1, 2 };

class RenderSystemTest : public ::testing::Test {
protected:
  EntityRegistry    registry;
  MockRenderer2D    renderer;
  MockWindowManager windows;
  RenderSystem      render{ registry, renderer, windows };
  WindowID          window = windows.OpenWindow( WindowDesc{ .title = "Main" } );
  MeshID            square = render.CreateMesh( SQUARE_POSITIONS, SQUARE_INDICES );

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
    for ( const MeshInstance & instance : renderer.LastFrame()[0].instances )
      colours.push_back( instance.colour );
    return colours;
  }
};

// A colour that names an instance in sorting tests.
constexpr std::array<float, 4> Colour( float id ) {
  return std::array<float, 4>{ id, 0, 0, 1 };
}

}

TEST_F( RenderSystemTest, StoresComponents ) {
  const EntityID entity = registry.CreateEntity();
  EXPECT_FALSE( render.HasComponent<Transform2D>( entity ) );

  render.AddComponent( entity, Transform2D{ .position = { 1, 2 }, .scale = { 3, 4 }, .rotation = 0.5f } );
  render.AddComponent( entity, Mesh2D{ .mesh = square, .layer = 2 } );
  EXPECT_TRUE( render.HasComponent<Transform2D>( entity ) );
  EXPECT_TRUE( render.HasComponent<Mesh2D>( entity ) );
  EXPECT_FALSE( render.HasComponent<Camera2D>( entity ) );
  EXPECT_EQ( render.GetComponent<Transform2D>( entity ), ( Transform2D{ .position = { 1, 2 }, .scale = { 3, 4 }, .rotation = 0.5f } ) );

  render.GetComponent<Mesh2D>( entity ).layer = 7;
  const RenderSystem & constRender            = render;
  EXPECT_EQ( constRender.GetComponent<Mesh2D>( entity ).layer, 7 );

  render.RemoveComponent<Mesh2D>( entity );
  EXPECT_FALSE( render.HasComponent<Mesh2D>( entity ) );
  EXPECT_THROW( render.RemoveComponent<Mesh2D>( entity ), Failure );
  EXPECT_THROW( render.AddComponent( entity, Transform2D{} ), Failure );

  registry.DestroyEntity( entity );
  const EntityID other = registry.CreateEntity();
  EXPECT_FALSE( render.HasComponent<Transform2D>( other ) );
}

TEST_F( RenderSystemTest, ComponentDefaults ) {
  EXPECT_EQ( Transform2D{}.scale, ( std::array<float, 2>{ 1, 1 } ) );
  EXPECT_EQ( Transform2D{}.rotation, 0.0f );
  EXPECT_EQ( Mesh2D{}.mesh, 0u );
  EXPECT_EQ( Mesh2D{}.colour, ( std::array<float, 4>{ 1, 1, 1, 1 } ) );
  EXPECT_EQ( Mesh2D{}.layer, 0 );
  EXPECT_EQ( Camera2D{}.zoom, 1.0f );
  EXPECT_EQ( Camera2D{}.clearColour, ( std::array<float, 4>{ 0, 0, 0, 1 } ) );
}

TEST_F( RenderSystemTest, ForwardsMeshCreationWithItsGeometry ) {
  const MeshID triangle = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );

  EXPECT_NE( square, 0u );
  EXPECT_NE( triangle, square );
  EXPECT_TRUE( render.IsMeshAlive( square ) );
  EXPECT_TRUE( render.IsMeshAlive( triangle ) );
  ASSERT_EQ( renderer.MeshCount(), 2u );
  EXPECT_EQ( renderer.MeshOf( square ), ( MockRenderer2D::Mesh{ .positions = SQUARE_POSITIONS, .indices = SQUARE_INDICES } ) );
  EXPECT_EQ( renderer.MeshOf( triangle ), ( MockRenderer2D::Mesh{ .positions = TRIANGLE_POSITIONS, .indices = TRIANGLE_INDICES } ) );
}

TEST_F( RenderSystemTest, ForwardsMeshDestruction ) {
  render.DestroyMesh( square );

  EXPECT_FALSE( render.IsMeshAlive( square ) );
  EXPECT_FALSE( renderer.HasMesh( square ) );
  EXPECT_EQ( renderer.MeshCount(), 0u );
}

TEST_F( RenderSystemTest, RejectsInvalidGeometry ) {
  const auto none     = std::vector<std::array<float, 2>>{};
  const auto noIndex  = std::vector<uint32_t>{};
  const auto partial  = std::vector<uint32_t>{ 0, 1, 2, 0 };
  const auto outRange = std::vector<uint32_t>{ 0, 1, 3 };

  EXPECT_FAILURE( render.CreateMesh( none, TRIANGLE_INDICES ) );
  EXPECT_FAILURE( render.CreateMesh( TRIANGLE_POSITIONS, noIndex ) );
  EXPECT_FAILURE( render.CreateMesh( TRIANGLE_POSITIONS, partial ) );
  EXPECT_FAILURE( render.CreateMesh( TRIANGLE_POSITIONS, outRange ) );

  // Nothing reached the renderer, and no ID was used up.
  EXPECT_EQ( renderer.MeshCount(), 1u );
  const MeshID next = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  EXPECT_EQ( MeshIDAllocator::IndexOf( next ), MeshIDAllocator::IndexOf( square ) + 1 );
}

TEST_F( RenderSystemTest, RejectsDeadAndStaleMeshIDs ) {
  EXPECT_THROW( render.DestroyMesh( 0 ), Failure );
  EXPECT_THROW( render.DestroyMesh( square + 1 ), Failure ); // Never created.

  render.DestroyMesh( square );
  EXPECT_THROW( render.DestroyMesh( square ), Failure );

  // The new mesh reuses the slot (see CheckIDFailsForDeadAndStaleMeshes for what that means for the old ID).
  const MeshID reused = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  EXPECT_EQ( MeshIDAllocator::IndexOf( reused ), MeshIDAllocator::IndexOf( square ) );
  EXPECT_TRUE( renderer.HasMesh( reused ) );
}

TEST_F( RenderSystemTest, CheckIDFailsForDeadAndStaleMeshes ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  EXPECT_NO_THROW( render.CheckID( square ) );
  EXPECT_THROW( render.CheckID( 0 ), Failure );
  EXPECT_THROW( render.CheckID( square + 1 ), Failure ); // Never created.

  render.DestroyMesh( square );
  EXPECT_THROW( render.CheckID( square ), Failure );

  const MeshID reused = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  ASSERT_EQ( MeshIDAllocator::IndexOf( reused ), MeshIDAllocator::IndexOf( square ) );
  EXPECT_NO_THROW( render.CheckID( reused ) );
  EXPECT_THROW( render.CheckID( square ), Failure );
}

TEST_F( RenderSystemTest, GathersInstancesWithTheirData ) {
  const MeshID triangle = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{ .position = { 1, 2 }, .scale = { 3, 4 }, .rotation = 0.25f }, Mesh2D{ .mesh = square, .colour = { 0.1f, 0.2f, 0.3f, 0.4f } } );
  AddMesh( Transform2D{ .position = { -1, 0 } }, Mesh2D{ .mesh = triangle } );

  render.Render();

  ASSERT_EQ( renderer.FrameCount(), 1u );
  ASSERT_EQ( renderer.LastFrame().size(), 1u );
  EXPECT_EQ( renderer.LastFrame()[0].instances, ( std::vector<MeshInstance>{
                                                  MeshInstance{ .position = { 1, 2 }, .scale = { 3, 4 }, .colour = { 0.1f, 0.2f, 0.3f, 0.4f }, .rotation = 0.25f, .mesh = square },
                                                  MeshInstance{ .position = { -1, 0 }, .scale = { 1, 1 }, .colour = { 1, 1, 1, 1 }, .rotation = 0, .mesh = triangle },
                                                } ) );
}

TEST_F( RenderSystemTest, PassesTheCameraAsTheView ) {
  AddCamera( Camera2D{ .window = window, .position = { 5, -6 }, .zoom = 32, .clearColour = { 0.5f, 0.6f, 0.7f, 1 } } );

  render.Render();

  ASSERT_EQ( renderer.LastFrame().size(), 1u );
  EXPECT_EQ( renderer.LastFrame()[0].window, window );
  EXPECT_EQ( renderer.LastFrame()[0].view, ( View2D{ .position = { 5, -6 }, .zoom = 32, .clearColour = { 0.5f, 0.6f, 0.7f, 1 } } ) );
  EXPECT_TRUE( renderer.LastFrame()[0].instances.empty() );
}

TEST_F( RenderSystemTest, ReadsComponentChangesEachFrame ) {
  const MeshID triangle = render.CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  AddCamera( Camera2D{ .window = window } );
  const EntityID entity = AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );

  render.Render();
  render.GetComponent<Transform2D>( entity ).position = { 9, 8 };
  render.GetComponent<Mesh2D>( entity ).mesh          = triangle;
  render.Render();

  ASSERT_EQ( renderer.FrameCount(), 2u );
  EXPECT_EQ( renderer.Frame( 0 )[0].instances[0].position, ( std::array<float, 2>{ 0, 0 } ) );
  EXPECT_EQ( renderer.Frame( 0 )[0].instances[0].mesh, square );
  EXPECT_EQ( renderer.Frame( 1 )[0].instances[0].position, ( std::array<float, 2>{ 9, 8 } ) );
  EXPECT_EQ( renderer.Frame( 1 )[0].instances[0].mesh, triangle );
}

TEST_F( RenderSystemTest, SortsByLayerThenEntityIndex ) {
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

TEST_F( RenderSystemTest, ClassifiesInstancesAsOpaqueUnlessAlphaIsBelowOne ) {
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

TEST_F( RenderSystemTest, OrdersOpaqueAndTranslucentInstancesTogether ) {
  // The renderer draws opaque instances out of order and derives depth from this order, so opacity must not move them.
  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = { 1, 0, 0, 0.5f }, .layer = 1 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = { 2, 0, 0, 1 }, .layer = 0 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = { 3, 0, 0, 1 }, .layer = 1 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = { 4, 0, 0, 0.5f }, .layer = 0 } );

  render.Render();

  EXPECT_EQ( LastColours(), ( std::vector<std::array<float, 4>>{ { 2, 0, 0, 1 }, { 4, 0, 0, 0.5f }, { 1, 0, 0, 0.5f }, { 3, 0, 0, 1 } } ) );
}

TEST_F( RenderSystemTest, RanksSparseLayersWithEntityIndexTieBreaks ) {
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

TEST_F( RenderSystemTest, RenderFailsForEntitiesOfDestroyedMeshes ) {
  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );
  render.Render();
  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 1 ) } ) );

  // A destroyed mesh still named by an entity is a bug, not something to skip.
  render.DestroyMesh( square );
  EXPECT_THROW( render.Render(), Failure );
}

TEST_F( RenderSystemTest, RenderFailsForEntitiesWithoutAMesh ) {
  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{}, Mesh2D{ .colour = Colour( 3 ) } ); // Mesh 0, never alive.

  EXPECT_THROW( render.Render(), Failure );
}

TEST_F( RenderSystemTest, RenderFailsForEntitiesOfStaleMeshes ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  AddCamera( Camera2D{ .window = window } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );

  // A new mesh in the destroyed one's slot has a new ID, so the entity that used the old one still fails.
  render.DestroyMesh( square );
  const MeshID reused = render.CreateMesh( SQUARE_POSITIONS, SQUARE_INDICES );
  ASSERT_EQ( MeshIDAllocator::IndexOf( reused ), MeshIDAllocator::IndexOf( square ) );
  EXPECT_THROW( render.Render(), Failure );
}

TEST_F( RenderSystemTest, RendersEachCameraIntoItsWindow ) {
  const WindowID second = windows.OpenWindow( WindowDesc{ .title = "Second" } );
  AddCamera( Camera2D{ .window = window, .zoom = 1 } );
  AddCamera( Camera2D{ .window = second, .zoom = 2 } );
  AddCamera( Camera2D{ .window = window, .zoom = 3 } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );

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
    EXPECT_EQ( call.instances.size(), 1u );
}

TEST_F( RenderSystemTest, RendersNothingIntoWindowsWithoutACamera ) {
  const WindowID noCamera = windows.OpenWindow( WindowDesc{ .title = "No camera" } );
  EXPECT_EQ( windows.Title( noCamera ), "No camera" );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );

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
  const EntityID meshOnly = registry.CreateEntity();
  render.AddComponent( meshOnly, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 2 ) } );

  render.Render();

  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ) } ) );
}

TEST_F( RenderSystemTest, SkipsDestroyedEntities ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID destroyed = AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 1 ) } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square, .colour = Colour( 2 ) } );
  registry.DestroyEntity( destroyed );

  render.Render();

  EXPECT_EQ( LastColours(), ( std::vector{ Colour( 2 ) } ) );
}

TEST_F( RenderSystemTest, ReusesTheInstanceArrayAcrossFrames ) {
  AddCamera( Camera2D{ .window = window } );
  const EntityID removed = AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );
  AddMesh( Transform2D{}, Mesh2D{ .mesh = square } );

  render.Render();
  registry.DestroyEntity( removed );
  render.Render();

  ASSERT_EQ( renderer.FrameCount(), 2u );
  EXPECT_EQ( renderer.Frame( 1 )[0].instances.size(), 2u );
  EXPECT_EQ( renderer.Frame( 1 )[0].data, renderer.Frame( 0 )[0].data );
}

TEST_F( RenderSystemTest, DestroysItsMeshesWhenDestroyed ) {
  auto otherRegistry = EntityRegistry{};
  auto otherRenderer = MockRenderer2D{};
  auto other         = std::optional<RenderSystem>{};
  other.emplace( otherRegistry, otherRenderer, windows );
  const MeshID kept      = other->CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  const MeshID destroyed = other->CreateMesh( TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  other->DestroyMesh( destroyed );
  ASSERT_TRUE( otherRenderer.HasMesh( kept ) );

  other.reset();
  EXPECT_EQ( otherRenderer.MeshCount(), 0u );
}

TEST_F( RenderSystemTest, FailsIfAComponentTypeIsTaken ) {
  EXPECT_THROW( ( RenderSystem{ registry, renderer, windows } ), Failure );
}
