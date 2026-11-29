#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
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
using skye::gfx::QuadInstance;
using skye::gfx::SDLGPURenderer2D;
using skye::gfx::View2D;
using skye::util::Failure;
using skye::window::SDLWindowManager;
using skye::window::WindowDesc;

using Pixel = std::array<uint8_t, 4>;

// Runs each test on one SDL_GPU driver (the parameter), with SDL's platform video driver, since Direct3D 12 needs real
// windows. Windows open hidden unless a test shows one. Skips if the driver cannot create a device here, for example
// on a machine without a GPU or without that API.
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
  }

  void TearDown() override {
    renderer.reset();
    windows.reset();
    SDL_Quit();
  }

  // Opens a hidden window.
  WindowID OpenHidden( std::array<int32_t, 2> size = { 320, 240 } ) {
    return windows->OpenWindow( WindowDesc{ .title = "sdl_gpu_renderer_2d_test", .size = size, .hidden = true } );
  }

  // Renders one frame of the quads into the window.
  void RenderFrame( WindowID window, const std::vector<QuadInstance> & quads ) {
    renderer->BeginFrame();
    renderer->Render( window, View2D{ .zoom = 10 }, quads );
    renderer->EndFrame();
  }
};

// A few overlapping quads of different layers' worth, one rotated.
const auto SOME_QUADS = std::vector<QuadInstance>{
  QuadInstance{ .position = { 0, 0 }, .size = { 4, 4 }, .colour = { 1, 0, 0, 1 } },
  QuadInstance{ .position = { 1, 1 }, .size = { 2, 3 }, .colour = { 0, 1, 0, 0.5f }, .rotation = 0.7f },
  QuadInstance{ .position = { -3, 2 }, .size = { 1, 1 }, .colour = { 0, 0, 1, 1 } },
};

// Returns the pixel at ( x, y ), counted from the top-left, of an RGBA8 image of the given width.
Pixel PixelAt( const std::vector<uint8_t> & image, int32_t width, int32_t x, int32_t y ) {
  const auto offset = ( static_cast<size_t>( y ) * static_cast<size_t>( width ) + static_cast<size_t>( x ) ) * 4;
  return Pixel{ image[offset], image[offset + 1], image[offset + 2], image[offset + 3] };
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
    EXPECT_NO_THROW( RenderFrame( window, SOME_QUADS ) );
  EXPECT_EQ( renderer->ClaimedWindowCount(), 1u );
}

TEST_P( SDLGPURenderer2DTest, RendersSeveralWindowsAndCamerasInOneFrame ) {
  const WindowID a = OpenHidden();
  const WindowID b = OpenHidden( { 200, 100 } );

  renderer->BeginFrame();
  renderer->Render( a, View2D{ .zoom = 10 }, SOME_QUADS );
  renderer->Render( b, View2D{ .zoom = 5 }, SOME_QUADS );
  renderer->Render( a, View2D{ .position = { 2, 0 }, .zoom = 20 }, std::vector<QuadInstance>{ SOME_QUADS[0] } );
  renderer->Render( b, View2D{}, std::vector<QuadInstance>{} );
  renderer->EndFrame();

  EXPECT_EQ( renderer->ClaimedWindowCount(), 2u );
}

TEST_P( SDLGPURenderer2DTest, GrowsItsBuffersForManyQuads ) {
  const WindowID window = OpenHidden();
  auto           quads  = std::vector<QuadInstance>( 5000, QuadInstance{ .size = { 0.1f, 0.1f }, .colour = { 1, 1, 1, 1 } } );

  RenderFrame( window, std::vector<QuadInstance>{ SOME_QUADS } );
  EXPECT_NO_THROW( RenderFrame( window, quads ) );
  quads.resize( 20000, quads[0] );
  EXPECT_NO_THROW( RenderFrame( window, quads ) );
}

TEST_P( SDLGPURenderer2DTest, RendersIntoMinimisedWindowsWithoutFailing ) {
  // One window is claimed before it is minimised (its swapchain then gives no texture), the other only afterwards.
  const WindowID claimedFirst   = OpenHidden();
  const WindowID minimisedFirst = OpenHidden();
  RenderFrame( claimedFirst, SOME_QUADS );
  for ( const WindowID window : { claimedFirst, minimisedFirst } ) {
    windows->Show( window );
    windows->Minimise( window );
  }

  // Minimising may take effect asynchronously, so keep rendering while SDL catches up.
  for ( int frame = 0; frame < 10; ++frame ) {
    SDL_PumpEvents();
    renderer->BeginFrame();
    EXPECT_NO_THROW( renderer->Render( claimedFirst, View2D{}, SOME_QUADS ) );
    EXPECT_NO_THROW( renderer->Render( minimisedFirst, View2D{}, SOME_QUADS ) );
    renderer->EndFrame();
  }

  for ( const WindowID window : { claimedFirst, minimisedFirst } )
    windows->Restore( window );
  SDL_PumpEvents();
  EXPECT_NO_THROW( RenderFrame( claimedFirst, SOME_QUADS ) );
  EXPECT_NO_THROW( RenderFrame( minimisedFirst, SOME_QUADS ) );
}

TEST_P( SDLGPURenderer2DTest, ReleasesAClaimedWindowWhenItCloses ) {
  const WindowID closing = OpenHidden();
  const WindowID staying = OpenHidden();
  RenderFrame( closing, SOME_QUADS );
  RenderFrame( staying, SOME_QUADS );
  ASSERT_EQ( renderer->ClaimedWindowCount(), 2u );

  windows->CloseWindow( closing );
  EXPECT_EQ( renderer->ClaimedWindowCount(), 1u );
  EXPECT_NO_THROW( RenderFrame( staying, SOME_QUADS ) );

  // A new window may reuse the closed one's slot; it is claimed afresh.
  const WindowID reopened = OpenHidden();
  EXPECT_NO_THROW( RenderFrame( reopened, SOME_QUADS ) );
  EXPECT_EQ( renderer->ClaimedWindowCount(), 2u );
}

TEST_P( SDLGPURenderer2DTest, FailsToCloseAWindowDuringAFrameThatRenderedIt ) {
  const WindowID window = OpenHidden();
  renderer->BeginFrame();
  renderer->Render( window, View2D{}, SOME_QUADS );

  EXPECT_THROW( windows->CloseWindow( window ), Failure );
  EXPECT_TRUE( windows->IsOpen( window ) );

  renderer->EndFrame();
  windows->CloseWindow( window );
  EXPECT_EQ( renderer->ClaimedWindowCount(), 0u );
}

TEST_P( SDLGPURenderer2DTest, ReleasesEveryWindowWhenDestroyed ) {
  const WindowID a = OpenHidden();
  const WindowID b = OpenHidden();
  RenderFrame( a, SOME_QUADS );
  RenderFrame( b, SOME_QUADS );

  renderer.reset();

  // The windows outlive the renderer and close normally; a new renderer can claim them again.
  windows->CloseWindow( a );
  renderer.emplace( *windows );
  EXPECT_NO_THROW( RenderFrame( b, SOME_QUADS ) );
}

TEST_P( SDLGPURenderer2DTest, DestroysCleanlyDuringAFrame ) {
  const WindowID window = OpenHidden();
  renderer->BeginFrame();
  renderer->Render( window, View2D{}, SOME_QUADS );

  renderer.reset();
  windows->CloseWindow( window );
}

TEST_P( SDLGPURenderer2DTest, FailsOutsideAFrameOrForAClosedWindow ) {
  const WindowID window = OpenHidden();
  EXPECT_THROW( renderer->Render( window, View2D{}, SOME_QUADS ), Failure );
  EXPECT_THROW( renderer->EndFrame(), Failure );

  windows->CloseWindow( window );
  renderer->BeginFrame();
  EXPECT_THROW( renderer->BeginFrame(), Failure );
  EXPECT_THROW( renderer->Render( window, View2D{}, SOME_QUADS ), Failure );
  renderer->EndFrame();
  EXPECT_THROW( std::ignore = renderer->RenderToImage( { 0, 4 }, View2D{}, SOME_QUADS ), Failure );
}

TEST_P( SDLGPURenderer2DTest, RendersTheClearColourAndQuadsIntoAnImage ) {
  // 100 x 100 pixels at 10 pixels per world unit shows x and y from -5 to 5, with y up.
  const auto view  = View2D{ .position = { 0, 0 }, .zoom = 10, .clearColour = { 0, 0, 1, 1 } };
  const auto quads = std::vector<QuadInstance>{
    QuadInstance{ .position = { 0, 2.5f }, .size = { 10, 5 }, .colour = { 1, 0, 0, 1 } },      // The top half, red.
    QuadInstance{ .position = { 2.5f, 2.5f }, .size = { 5, 5 }, .colour = { 0, 1, 0, 0.5f } }, // Half-green over its top-right quarter.
  };

  const std::vector<uint8_t> image = renderer->RenderToImage( { 100, 100 }, view, quads );
  ASSERT_EQ( image.size(), 100u * 100u * 4u );

  EXPECT_EQ( PixelAt( image, 100, 50, 90 ), ( Pixel{ 0, 0, 255, 255 } ) ); // Bottom: the clear colour.
  EXPECT_EQ( PixelAt( image, 100, 25, 10 ), ( Pixel{ 255, 0, 0, 255 } ) ); // Top left: the red quad.

  // Top right: green at half alpha over red, so about half of each.
  const Pixel blended = PixelAt( image, 100, 75, 10 );
  EXPECT_NEAR( blended[0], 128, 2 );
  EXPECT_NEAR( blended[1], 128, 2 );
  EXPECT_EQ( blended[2], 0 );
  EXPECT_EQ( blended[3], 255 );
}

TEST_P( SDLGPURenderer2DTest, FollowsTheViewAndRotation ) {
  // The camera at ( 10, 0 ) puts a quad there at the image's centre. Rotating a 8 x 2 quad a quarter turn makes it
  // 2 wide and 8 tall.
  const auto view  = View2D{ .position = { 10, 0 }, .zoom = 10, .clearColour = { 0, 0, 0, 1 } };
  const auto quads = std::vector<QuadInstance>{
    QuadInstance{ .position = { 10, 0 }, .size = { 8, 2 }, .colour = { 1, 1, 1, 1 }, .rotation = 1.5707964f },
  };

  const std::vector<uint8_t> image = renderer->RenderToImage( { 100, 100 }, view, quads );

  EXPECT_EQ( PixelAt( image, 100, 50, 15 ), ( Pixel{ 255, 255, 255, 255 } ) ); // Above the centre, inside.
  EXPECT_EQ( PixelAt( image, 100, 50, 85 ), ( Pixel{ 255, 255, 255, 255 } ) ); // Below the centre, inside.
  EXPECT_EQ( PixelAt( image, 100, 80, 50 ), ( Pixel{ 0, 0, 0, 255 } ) );       // Right of the centre, outside.
}
