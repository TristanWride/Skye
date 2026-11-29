#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/Renderer2D.hpp"
#include "skye/sdl/SDLGPURenderer2D.hpp"
#include "skye/sdl/SDLWindowManager.hpp"
#include "skye/window/WindowManager.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace {

using skye::WindowID;
using skye::gfx::MeshID;
using skye::gfx::MeshIDAllocator;
using skye::gfx::MeshInstance;
using skye::gfx::SDLGPURenderer2D;
using skye::gfx::View2D;
using skye::util::Failure;
using skye::window::SDLWindowManager;
using skye::window::WindowDesc;

using Pixel     = std::array<uint8_t, 4>;
using Positions = std::vector<std::array<float, 2>>;
using Indices   = std::vector<uint32_t>;

// A unit square centred on the origin: bottom-left, bottom-right, top-left, top-right, as two counter-clockwise
// triangles.
const auto SQUARE_POSITIONS = Positions{ { -0.5f, -0.5f }, { 0.5f, -0.5f }, { -0.5f, 0.5f }, { 0.5f, 0.5f } };
const auto SQUARE_INDICES   = Indices{ 0, 1, 2, 2, 1, 3 };

// A counter-clockwise triangle pointing up, from ( -1, -1 ) to ( 1, 1 ).
const auto TRIANGLE_POSITIONS = Positions{ { 0, 1 }, { -1, -1 }, { 1, -1 } };
const auto TRIANGLE_INDICES   = Indices{ 0, 1, 2 };

// The same triangle wound clockwise, a back face.
const auto CLOCKWISE_INDICES = Indices{ 0, 2, 1 };

// A counter-clockwise right triangle in the positive quadrant, which shows which way it was mirrored.
const auto CORNER_POSITIONS = Positions{ { 0, 0 }, { 1, 0 }, { 0, 1 } };

constexpr MeshID SQUARE   = 1;
constexpr MeshID TRIANGLE = 2;

constexpr Pixel RED   = { 255, 0, 0, 255 };
constexpr Pixel GREEN = { 0, 255, 0, 255 };
constexpr Pixel BLUE  = { 0, 0, 255, 255 };
constexpr Pixel BLACK = { 0, 0, 0, 255 };

// 100 x 100 pixels at 10 pixels per world unit shows x and y from -5 to 5, with y up, over black.
constexpr auto IMAGE_VIEW = View2D{ .position = { 0, 0 }, .zoom = 10, .clearColour = { 0, 0, 0, 1 } };

// Runs each test on one SDL_GPU driver (the parameter), with SDL's platform video driver, since Direct3D 12 needs real
// windows. Windows open hidden unless a test shows one. Skips if the driver cannot create a device here, for example
// on a machine without a GPU or without that API. Every test starts with the SQUARE and TRIANGLE meshes.
class SDLGPURenderer2DTest : public ::testing::TestWithParam<std::string> {
protected:
  std::optional<SDLWindowManager> windows;
  std::optional<SDLGPURenderer2D> renderer;

  void SetUp() override {
    std::ignore = SDL_ResetHint( SDL_HINT_VIDEO_DRIVER ); // False if it was not set.
    ASSERT_TRUE( SDL_SetHint( SDL_HINT_GPU_DRIVER, GetParam().c_str() ) );
    windows.emplace();
    try {
      renderer.emplace( *windows );
    } catch ( const Failure & ) {
      GTEST_SKIP() << "No " << GetParam() << " GPU device can be created here.";
    }
    CreateMeshes();
  }

  void TearDown() override {
    renderer.reset();
    windows.reset();
    SDL_Quit();
  }

  // Creates the SQUARE and TRIANGLE meshes, as SetUp() does for each renderer.
  void CreateMeshes() {
    renderer->CreateMesh( SQUARE, SQUARE_POSITIONS, SQUARE_INDICES );
    renderer->CreateMesh( TRIANGLE, TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  }

  // Opens a hidden window.
  WindowID OpenHidden( std::array<int32_t, 2> size = { 320, 240 } ) {
    return windows->OpenWindow( WindowDesc{ .title = "sdl_gpu_renderer_2d_test", .size = size, .hidden = true } );
  }

  // Renders one frame of the instances into the window.
  void RenderFrame( WindowID window, const std::vector<MeshInstance> & instances ) {
    renderer->BeginFrame();
    renderer->Render( window, View2D{ .zoom = 10 }, instances );
    renderer->EndFrame();
  }

  // Renders the instances into a 100 x 100 image through IMAGE_VIEW.
  std::vector<uint8_t> RenderImage( const std::vector<MeshInstance> & instances ) {
    return renderer->RenderToImage( { 100, 100 }, IMAGE_VIEW, instances );
  }
};

// Returns an opaque instance of the mesh.
MeshInstance Instance( MeshID mesh, std::array<float, 2> position, std::array<float, 2> scale, Pixel colour, float rotation = 0 ) {
  return MeshInstance{
    .position = position,
    .scale    = scale,
    .colour   = { colour[0] / 255.0f, colour[1] / 255.0f, colour[2] / 255.0f, colour[3] / 255.0f },
    .rotation = rotation,
    .mesh     = mesh,
  };
}

// A few overlapping instances of both meshes, one rotated and one translucent.
const auto SOME_INSTANCES = std::vector<MeshInstance>{
  Instance( SQUARE, { 0, 0 }, { 4, 4 }, RED ),
  MeshInstance{ .position = { 1, 1 }, .scale = { 2, 3 }, .colour = { 0, 1, 0, 0.5f }, .rotation = 0.7f, .mesh = TRIANGLE },
  Instance( SQUARE, { -3, 2 }, { 1, 1 }, BLUE ),
};

// Returns the pixel at ( x, y ), counted from the top-left, of an RGBA8 image of the given width.
Pixel PixelAt( const std::vector<uint8_t> & image, int32_t width, int32_t x, int32_t y ) {
  const auto offset = ( static_cast<size_t>( y ) * static_cast<size_t>( width ) + static_cast<size_t>( x ) ) * 4;
  return Pixel{ image[offset], image[offset + 1], image[offset + 2], image[offset + 3] };
}

// Returns the pixel of a RenderImage() image showing world position ( x, y ).
Pixel WorldPixel( const std::vector<uint8_t> & image, float x, float y ) {
  return PixelAt( image, 100, static_cast<int32_t>( ( x + 5 ) * 10 ), static_cast<int32_t>( ( 5 - y ) * 10 ) );
}

}

INSTANTIATE_TEST_SUITE_P( Drivers, SDLGPURenderer2DTest, ::testing::Values( "vulkan", "direct3d12" ), []( const auto & info ) { return info.param; } );

TEST_P( SDLGPURenderer2DTest, CreatesADeviceOnTheRequestedDriver ) {
  EXPECT_EQ( std::string{ renderer->DriverName() }, GetParam() );
  EXPECT_EQ( renderer->ClaimedWindowCount(), 0u );
}

TEST_P( SDLGPURenderer2DTest, RendersFramesIntoAHiddenWindow ) {
  const WindowID window = OpenHidden();

  for ( int frame = 0; frame < 3; ++frame )
    EXPECT_NO_THROW( RenderFrame( window, SOME_INSTANCES ) );
  EXPECT_EQ( renderer->ClaimedWindowCount(), 1u );
}

TEST_P( SDLGPURenderer2DTest, RendersSeveralWindowsAndCamerasInOneFrame ) {
  const WindowID a = OpenHidden();
  const WindowID b = OpenHidden( { 200, 100 } );

  renderer->BeginFrame();
  renderer->Render( a, View2D{ .zoom = 10 }, SOME_INSTANCES );
  renderer->Render( b, View2D{ .zoom = 5 }, SOME_INSTANCES );
  renderer->Render( a, View2D{ .position = { 2, 0 }, .zoom = 20 }, std::vector<MeshInstance>{ SOME_INSTANCES[0] } );
  renderer->Render( b, View2D{}, std::vector<MeshInstance>{} );
  renderer->EndFrame();

  EXPECT_EQ( renderer->ClaimedWindowCount(), 2u );
}

TEST_P( SDLGPURenderer2DTest, RendersIntoMinimisedWindowsWithoutFailing ) {
  // One window is claimed before it is minimised (its swapchain then gives no texture), the other only afterwards.
  const WindowID claimedFirst   = OpenHidden();
  const WindowID minimisedFirst = OpenHidden();
  RenderFrame( claimedFirst, SOME_INSTANCES );
  for ( const WindowID window : { claimedFirst, minimisedFirst } ) {
    windows->Show( window );
    windows->Minimise( window );
  }

  // Minimising may take effect asynchronously, so keep rendering while SDL catches up.
  for ( int frame = 0; frame < 10; ++frame ) {
    SDL_PumpEvents();
    renderer->BeginFrame();
    EXPECT_NO_THROW( renderer->Render( claimedFirst, View2D{}, SOME_INSTANCES ) );
    EXPECT_NO_THROW( renderer->Render( minimisedFirst, View2D{}, SOME_INSTANCES ) );
    renderer->EndFrame();
  }

  for ( const WindowID window : { claimedFirst, minimisedFirst } )
    windows->Restore( window );
  SDL_PumpEvents();
  EXPECT_NO_THROW( RenderFrame( claimedFirst, SOME_INSTANCES ) );
  EXPECT_NO_THROW( RenderFrame( minimisedFirst, SOME_INSTANCES ) );
}

TEST_P( SDLGPURenderer2DTest, ReleasesAClaimedWindowWhenItCloses ) {
  const WindowID closing = OpenHidden();
  const WindowID staying = OpenHidden();
  RenderFrame( closing, SOME_INSTANCES );
  RenderFrame( staying, SOME_INSTANCES );
  ASSERT_EQ( renderer->ClaimedWindowCount(), 2u );

  windows->CloseWindow( closing );
  EXPECT_EQ( renderer->ClaimedWindowCount(), 1u );
  EXPECT_NO_THROW( RenderFrame( staying, SOME_INSTANCES ) );

  // A new window may reuse the closed one's slot; it is claimed afresh.
  const WindowID reopened = OpenHidden();
  EXPECT_NO_THROW( RenderFrame( reopened, SOME_INSTANCES ) );
  EXPECT_EQ( renderer->ClaimedWindowCount(), 2u );
}

TEST_P( SDLGPURenderer2DTest, FailsToCloseAWindowDuringAFrameThatRenderedIt ) {
  const WindowID window = OpenHidden();
  renderer->BeginFrame();
  renderer->Render( window, View2D{}, SOME_INSTANCES );

  EXPECT_THROW( windows->CloseWindow( window ), Failure );
  EXPECT_TRUE( windows->IsOpen( window ) );

  renderer->EndFrame();
  windows->CloseWindow( window );
  EXPECT_EQ( renderer->ClaimedWindowCount(), 0u );
}

TEST_P( SDLGPURenderer2DTest, ReleasesEveryWindowWhenDestroyed ) {
  const WindowID a = OpenHidden();
  const WindowID b = OpenHidden();
  RenderFrame( a, SOME_INSTANCES );
  RenderFrame( b, SOME_INSTANCES );

  renderer.reset();

  // The windows outlive the renderer and close normally; a new renderer can claim them again.
  windows->CloseWindow( a );
  renderer.emplace( *windows );
  CreateMeshes();
  EXPECT_NO_THROW( RenderFrame( b, SOME_INSTANCES ) );
}

TEST_P( SDLGPURenderer2DTest, DestroysCleanlyDuringAFrame ) {
  const WindowID window = OpenHidden();
  renderer->BeginFrame();
  renderer->Render( window, View2D{}, SOME_INSTANCES );

  renderer.reset();
  windows->CloseWindow( window );
}

TEST_P( SDLGPURenderer2DTest, FailsOutsideAFrameOrForAClosedWindow ) {
  const WindowID window = OpenHidden();
  EXPECT_THROW( renderer->Render( window, View2D{}, SOME_INSTANCES ), Failure );
  EXPECT_THROW( renderer->EndFrame(), Failure );

  windows->CloseWindow( window );
  renderer->BeginFrame();
  EXPECT_THROW( renderer->BeginFrame(), Failure );
  EXPECT_THROW( renderer->Render( window, View2D{}, SOME_INSTANCES ), Failure );
  renderer->EndFrame();
  EXPECT_THROW( std::ignore = renderer->RenderToImage( { 0, 4 }, View2D{}, SOME_INSTANCES ), Failure );
}

TEST_P( SDLGPURenderer2DTest, FailsForInvalidMeshesAndIDs ) {
  EXPECT_THROW( renderer->CreateMesh( 0, SQUARE_POSITIONS, SQUARE_INDICES ), Failure );
  EXPECT_THROW( renderer->CreateMesh( SQUARE, SQUARE_POSITIONS, SQUARE_INDICES ), Failure );
  EXPECT_THROW( renderer->CreateMesh( MeshIDAllocator::MakeID( 1, 1 ), SQUARE_POSITIONS, SQUARE_INDICES ), Failure ); // SQUARE's slot.
  EXPECT_THROW( renderer->CreateMesh( 3, Positions{}, SQUARE_INDICES ), Failure );
  EXPECT_THROW( renderer->CreateMesh( 3, SQUARE_POSITIONS, Indices{ 0, 1 } ), Failure );
  EXPECT_THROW( renderer->CreateMesh( 3, SQUARE_POSITIONS, Indices{ 0, 1, 4 } ), Failure );
  EXPECT_THROW( renderer->DestroyMesh( 3 ), Failure );
  EXPECT_THROW( renderer->DestroyMesh( MeshIDAllocator::MakeID( 1, 1 ) ), Failure );
  EXPECT_THROW( std::ignore = RenderImage( { Instance( 3, { 0, 0 }, { 1, 1 }, RED ) } ), Failure );
}

TEST_P( SDLGPURenderer2DTest, RendersARectangleAndATriangleIntoAnImage ) {
  const auto view      = View2D{ .position = { 0, 0 }, .zoom = 10, .clearColour = { 0, 0, 1, 1 } };
  const auto instances = std::vector<MeshInstance>{
    Instance( SQUARE, { 0, 2.5f }, { 10, 5 }, RED ),                                                            // The top half, red.
    MeshInstance{ .position = { 2.5f, 2.5f }, .scale = { 5, 5 }, .colour = { 0, 1, 0, 0.5f }, .mesh = SQUARE }, // Half-green over its top-right quarter.
    Instance( TRIANGLE, { 0, -2.5f }, { 2, 2 }, GREEN ),                                                        // In the bottom half.
  };

  const std::vector<uint8_t> image = renderer->RenderToImage( { 100, 100 }, view, instances );
  ASSERT_EQ( image.size(), 100u * 100u * 4u );

  EXPECT_EQ( WorldPixel( image, -4, -4 ), BLUE ); // Bottom corner: the clear colour.
  EXPECT_EQ( WorldPixel( image, -2.5f, 2.5f ), RED );
  EXPECT_EQ( WorldPixel( image, 0, -2.5f ), GREEN );     // The triangle's centre.
  EXPECT_EQ( WorldPixel( image, 0, -0.25f ), BLUE );     // Above its apex.
  EXPECT_EQ( WorldPixel( image, -1.5f, -1.5f ), BLUE );  // Beside it, outside the slope.
  EXPECT_EQ( WorldPixel( image, 1.5f, -4.25f ), GREEN ); // Inside its base.

  // Top right: green at half alpha over red, so about half of each.
  const Pixel blended = WorldPixel( image, 2.5f, 2.5f );
  EXPECT_NEAR( blended[0], 128, 2 );
  EXPECT_NEAR( blended[1], 128, 2 );
  EXPECT_EQ( blended[2], 0 );
  EXPECT_EQ( blended[3], 255 );
}

TEST_P( SDLGPURenderer2DTest, DrawsInterleavedMeshesInOrderWithOneIndirectDraw ) {
  // Square, square, triangle, square: three draw commands, the first for two instances and the last starting at the
  // fourth. Each instance covers the centre of the one before, so a wrong first instance shows the wrong colour.
  const auto instances = std::vector<MeshInstance>{
    Instance( SQUARE, { 0, 0 }, { 10, 10 }, RED ),
    Instance( SQUARE, { -4, 4 }, { 1, 1 }, BLUE ),
    Instance( TRIANGLE, { 0, 0 }, { 4, 4 }, GREEN ),
    Instance( SQUARE, { 0, 0 }, { 2, 2 }, BLUE ),
  };

  const std::vector<uint8_t> image = RenderImage( instances );

  EXPECT_EQ( renderer->LastDrawCount(), 1u );
  EXPECT_EQ( WorldPixel( image, 4.5f, -4.5f ), RED );
  EXPECT_EQ( WorldPixel( image, -4, 4 ), BLUE );
  EXPECT_EQ( WorldPixel( image, 0, -3 ), GREEN );
  EXPECT_EQ( WorldPixel( image, 0, 0 ), BLUE );
}

TEST_P( SDLGPURenderer2DTest, FollowsTheViewScaleAndRotation ) {
  // The camera at ( 10, 0 ) puts an instance there at the image's centre. Rotating an 8 x 2 square a quarter turn
  // makes it 2 wide and 8 tall.
  const auto view      = View2D{ .position = { 10, 0 }, .zoom = 10, .clearColour = { 0, 0, 0, 1 } };
  const auto instances = std::vector<MeshInstance>{
    Instance( SQUARE, { 10, 0 }, { 8, 2 }, { 255, 255, 255, 255 }, 1.5707964f ),
  };

  const std::vector<uint8_t> image = renderer->RenderToImage( { 100, 100 }, view, instances );

  EXPECT_EQ( PixelAt( image, 100, 50, 15 ), ( Pixel{ 255, 255, 255, 255 } ) ); // Above the centre, inside.
  EXPECT_EQ( PixelAt( image, 100, 50, 85 ), ( Pixel{ 255, 255, 255, 255 } ) ); // Below the centre, inside.
  EXPECT_EQ( PixelAt( image, 100, 80, 50 ), BLACK );                           // Right of the centre, outside.
}

TEST_P( SDLGPURenderer2DTest, CullsClockwiseTriangles ) {
  renderer->CreateMesh( 3, TRIANGLE_POSITIONS, CLOCKWISE_INDICES );

  const std::vector<uint8_t> image = RenderImage( {
    Instance( TRIANGLE, { -2.5f, 0 }, { 2, 2 }, GREEN ),
    Instance( 3, { 2.5f, 0 }, { 2, 2 }, RED ),
  } );

  EXPECT_EQ( WorldPixel( image, -2.5f, 0 ), GREEN ); // Counter-clockwise: drawn.
  EXPECT_EQ( WorldPixel( image, 2.5f, 0 ), BLACK );  // Clockwise: culled.
}

TEST_P( SDLGPURenderer2DTest, DrawsMirroredInstancesFrontFaces ) {
  renderer->CreateMesh( 3, CORNER_POSITIONS, TRIANGLE_INDICES );
  renderer->CreateMesh( 4, CORNER_POSITIONS, CLOCKWISE_INDICES );

  // Mirrored in x, the corner covers x from -4 to 0; mirrored in both (a half turn), it covers the negative quadrant.
  const std::vector<uint8_t> image = RenderImage( {
    Instance( 3, { 0, 0 }, { -4, 4 }, GREEN ),
    Instance( 3, { 0, 0 }, { -4, -4 }, BLUE ),
    Instance( 4, { 0, 0 }, { 4, -4 }, RED ), // Clockwise in the mesh, so culled though mirrored.
  } );

  EXPECT_EQ( WorldPixel( image, -1, 1 ), GREEN );
  EXPECT_EQ( WorldPixel( image, 1, 1 ), BLACK );
  EXPECT_EQ( WorldPixel( image, -1, -1 ), BLUE );
  EXPECT_EQ( WorldPixel( image, 1, -1 ), BLACK );
}

TEST_P( SDLGPURenderer2DTest, KeepsTheOrderAcrossMirroredAndUnmirroredInstances ) {
  const auto instances = std::vector<MeshInstance>{
    Instance( SQUARE, { 0, 0 }, { 10, 10 }, RED ),
    Instance( SQUARE, { 0, 0 }, { -8, 8 }, GREEN ),
    Instance( TRIANGLE, { 0, 0 }, { -1, 1 }, BLUE ),
    Instance( SQUARE, { 0, 0 }, { 1, 1 }, RED ),
  };

  const std::vector<uint8_t> image = RenderImage( instances );

  // Unmirrored, mirrored (two commands), unmirrored: one indirect draw per change of pipeline.
  EXPECT_EQ( renderer->LastDrawCount(), 3u );
  EXPECT_EQ( WorldPixel( image, 4.5f, 4.5f ), RED );
  EXPECT_EQ( WorldPixel( image, 3, 3 ), GREEN );
  EXPECT_EQ( WorldPixel( image, 0, -0.75f ), BLUE );
  EXPECT_EQ( WorldPixel( image, 0, 0 ), RED );

  std::ignore = RenderImage( std::vector<MeshInstance>{} );
  EXPECT_EQ( renderer->LastDrawCount(), 0u );
}

TEST_P( SDLGPURenderer2DTest, GrowsItsBuffersForManyMeshesAndInstances ) {
  const WindowID window = OpenHidden();
  RenderFrame( window, SOME_INSTANCES );

  // 1000 more meshes, each a square of its own size, so the geometry buffers regrow between frames.
  constexpr uint32_t MESHES = 1000;
  for ( uint32_t i = 0; i < MESHES; ++i ) {
    const float half = 0.01f * static_cast<float>( i + 1 );
    renderer->CreateMesh( 3 + i, Positions{ { -half, -half }, { half, -half }, { -half, half }, { half, half } }, SQUARE_INDICES );
  }

  auto instances = std::vector<MeshInstance>{};
  for ( uint32_t i = 0; i < 20000; ++i )
    instances.push_back( Instance( 3 + i % MESHES, { 0, 0 }, { 0.1f, 0.1f }, RED ) );
  EXPECT_NO_THROW( RenderFrame( window, instances ) );

  // The last instance, of the last and largest mesh (20 x 20), covers the whole image.
  instances.push_back( Instance( 3 + MESHES - 1, { 0, 0 }, { 1, 1 }, GREEN ) );
  const std::vector<uint8_t> image = RenderImage( instances );
  EXPECT_EQ( WorldPixel( image, -4.5f, 4.5f ), GREEN );
  EXPECT_EQ( WorldPixel( image, 4.5f, -4.5f ), GREEN );
}

TEST_P( SDLGPURenderer2DTest, DestroysAndRecreatesMeshes ) {
  const WindowID window = OpenHidden();
  RenderFrame( window, SOME_INSTANCES );

  // The triangle's slot gets a square at a new generation.
  renderer->DestroyMesh( TRIANGLE );
  const MeshID square = MeshIDAllocator::MakeID( MeshIDAllocator::IndexOf( TRIANGLE ), 1 );
  renderer->CreateMesh( square, SQUARE_POSITIONS, SQUARE_INDICES );
  EXPECT_THROW( std::ignore = RenderImage( { Instance( TRIANGLE, { 0, 0 }, { 1, 1 }, RED ) } ), Failure );

  const std::vector<uint8_t> image = RenderImage( { Instance( square, { 0, 0 }, { 4, 4 }, GREEN ) } );
  EXPECT_EQ( WorldPixel( image, 0, 1.5f ), GREEN ); // Where the triangle's slope would not reach.
  EXPECT_EQ( WorldPixel( image, -1.5f, 1.5f ), GREEN );

  // Destroying a mesh mid-frame does not disturb what is already drawn; the geometry is compacted and drawn again.
  renderer->BeginFrame();
  renderer->Render( window, View2D{ .zoom = 10 }, std::vector{ Instance( SQUARE, { 0, 0 }, { 2, 2 }, RED ), Instance( square, { 1, 1 }, { 1, 1 }, GREEN ) } );
  renderer->DestroyMesh( SQUARE );
  renderer->Render( window, View2D{ .zoom = 10 }, std::vector{ Instance( square, { 0, 0 }, { 1, 1 }, BLUE ) } );
  renderer->EndFrame();

  const std::vector<uint8_t> after = RenderImage( { Instance( square, { 0, 0 }, { 4, 4 }, BLUE ) } );
  EXPECT_EQ( WorldPixel( after, -1.5f, 1.5f ), BLUE );
  EXPECT_EQ( WorldPixel( after, 2.5f, 2.5f ), BLACK );
}

TEST_P( SDLGPURenderer2DTest, DoesNotGrowItsStorageWithRepeatedCreateAndDestroy ) {
  const WindowID window = OpenHidden();
  const size_t   before = renderer->StoredVertexCount();

  for ( uint32_t generation = 0; generation < 200; ++generation ) {
    const MeshID mesh = MeshIDAllocator::MakeID( 3, generation );
    renderer->CreateMesh( mesh, TRIANGLE_POSITIONS, TRIANGLE_INDICES );
    RenderFrame( window, { Instance( mesh, { 0, 0 }, { 1, 1 }, RED ), Instance( SQUARE, { 1, 1 }, { 1, 1 }, BLUE ) } );
    renderer->DestroyMesh( mesh );
    EXPECT_LE( renderer->StoredVertexCount(), 2 * before + TRIANGLE_POSITIONS.size() );
  }

  // The meshes that stayed are intact after every compaction.
  const std::vector<uint8_t> image = RenderImage( { Instance( SQUARE, { 0, 0 }, { 2, 2 }, RED ), Instance( TRIANGLE, { 3, 3 }, { 1, 1 }, GREEN ) } );
  EXPECT_EQ( WorldPixel( image, 0, 0 ), RED );
  EXPECT_EQ( WorldPixel( image, 3, 3 ), GREEN );
  EXPECT_EQ( WorldPixel( image, -3, -3 ), BLACK );
}
