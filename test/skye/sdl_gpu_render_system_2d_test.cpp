#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/IDConfig.hpp"
#include "skye/MenuText.hpp"
#include "skye/Options.hpp"
#include "skye/Util.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/RenderTarget2D.hpp"
#include "skye/sdl/SDLGPURenderSystem2D.hpp"
#include "skye/sdl/SDLWindowManager.hpp"
#include "skye/testing/ExpectFailure.hpp"
#include "skye/testing/MockStorage.hpp"
#include "skye/testing/MockWindowManager.hpp"
#include "skye/testing/TestMeshes.hpp"
#include "skye/window/WindowManager.hpp"

#include <SDL3/SDL.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using skye::ChoiceDomain;
using skye::ConfigManager;
using skye::EntityRegistry;
using skye::OptionChoice;
using skye::WindowID;
using skye::gfx::MeshID;
using skye::gfx::MeshIDAllocator;
using skye::gfx::MeshInstance;
using skye::gfx::RenderTarget2D;
using skye::gfx::View2D;
using skye::sdl::SDLGPURenderSystem2D;
using skye::sdl::SDLGPURenderTarget2D;
using skye::sdl::SDLWindowManager;
using skye::testing::MockStorage;
using skye::testing::SQUARE_INDICES;
using skye::testing::SQUARE_POSITIONS;
using skye::testing::TRIANGLE_INDICES;
using skye::testing::TRIANGLE_POSITIONS;
using skye::util::Failure;
using skye::window::WindowDesc;

using Pixel     = std::array<uint8_t, 4>;
using Positions = std::vector<std::array<float, 2>>;
using Indices   = std::vector<uint32_t>;

/// SDLGPURenderSystem2D with its protected hooks made public, so tests can drive it directly.
class TestableSDLGPURenderSystem2D : public SDLGPURenderSystem2D {
public:
  using SDLGPURenderSystem2D::BeginFrame;
  using SDLGPURenderSystem2D::CreateWindowTarget;
  using SDLGPURenderSystem2D::DiscardMesh;
  using SDLGPURenderSystem2D::EndFrame;
  using SDLGPURenderSystem2D::SDLGPURenderSystem2D;
  using SDLGPURenderSystem2D::UploadMesh;
};

/// The same triangle wound clockwise, a back face.
const auto CLOCKWISE_INDICES = Indices{ 0, 2, 1 };

/// A counter-clockwise right triangle in the positive quadrant, which shows which way it was mirrored.
const auto CORNER_POSITIONS = Positions{ { 0, 0 }, { 1, 0 }, { 0, 1 } };

/// The choice that turns antialiasing off, which every GPU offers.
constexpr auto OFF = SDLGPURenderSystem2D::ANTIALIASING_CHOICES.front();

/// Returns the samples per pixel of an antialiasing choice's key.
uint32_t SamplesOf( std::string_view key ) {
  return std::ranges::find( SDLGPURenderSystem2D::ANTIALIASING_CHOICES, key, &SDLGPURenderSystem2D::AntialiasingChoice::key )->samples;
}

/// A key no GPU offers, since no choice has 16 samples.
constexpr std::string_view NEVER_OFFERED_KEY = "msaa16";

constexpr MeshID SQUARE   = 1;
constexpr MeshID TRIANGLE = 2;

constexpr Pixel RED   = { 255, 0, 0, 255 };
constexpr Pixel GREEN = { 0, 255, 0, 255 };
constexpr Pixel BLUE  = { 0, 0, 255, 255 };
constexpr Pixel BLACK = { 0, 0, 0, 255 };
constexpr Pixel WHITE = { 255, 255, 255, 255 };

/// The images tests draw are IMAGE_SIZE pixels square, in RGBA8: BYTES_PER_PIXEL each.
constexpr size_t BYTES_PER_PIXEL = std::tuple_size_v<Pixel>;
constexpr size_t IMAGE_SIZE      = 100;

/// An IMAGE_SIZE image at 10 pixels per world unit shows x and y from -5 to 5, with y up, over black.
constexpr auto IMAGE_VIEW = View2D{ .position = { 0, 0 }, .zoom = 10, .clearColour = { 0, 0, 0, 1 } };

/// How far from the centre of an IMAGE_VIEW image its edges are, in world units.
constexpr float IMAGE_HALF_EXTENT = static_cast<float>( IMAGE_SIZE ) / ( 2 * IMAGE_VIEW.zoom );

/// Runs each test on one SDL_GPU driver (the parameter), with SDL's platform video driver, since Direct3D 12 needs real
/// windows. Windows open hidden unless a test shows one. Skips if the driver cannot create a device here, for example
/// on a machine without a GPU or without that API. Every test starts with the SQUARE and TRIANGLE meshes, and with a
/// config manager over empty storage.
class SDLGPURenderSystem2DTest : public ::testing::TestWithParam<std::string> {
protected:
  EntityRegistry                              registry;
  MockStorage                                 storage;
  ConfigManager                               config{ storage };
  std::optional<SDLWindowManager>             windows;
  std::optional<TestableSDLGPURenderSystem2D> renderSystem;
  /// The window targets made so far, by window. Each must go before its window closes (see CloseWindow()).
  std::map<WindowID, std::unique_ptr<RenderTarget2D>> targets;

  void SetUp() override {
    SDL_ResetHint( SDL_HINT_VIDEO_DRIVER ); // False if it was not set.
    ASSERT_TRUE( SDL_SetHint( SDL_HINT_GPU_DRIVER, GetParam().c_str() ) );
    windows.emplace();
    try {
      renderSystem.emplace( registry, *windows, config );
    } catch ( const Failure & ) {
      GTEST_SKIP() << "No " << GetParam() << " GPU device can be created here.";
    }
    CreateMeshes();
  }

  void TearDown() override {
    targets.clear();
    renderSystem.reset();
    windows.reset();
    SDL_Quit();
  }

  /// Sets the antialiasing option to the most samples per pixel the GPU offers up to the count, as it takes effect.
  void SetSamples( uint32_t samples ) {
    const auto & domain = std::get<ChoiceDomain>( renderSystem->GetOptions().Descriptors()[SDLGPURenderSystem2D::ANTIALIASING].domain );
    auto         choice = uint32_t{ 0 };
    for ( uint32_t index = 0; index < domain.choices.size(); ++index )
      if ( SamplesOf( domain.choices[index].key ) <= samples ) choice = index;
    renderSystem->GetOptions().Set( SDLGPURenderSystem2D::ANTIALIASING, OptionChoice{ choice } );
  }

  /// Replaces the render system with a new one, which reads its config file as it is now, and creates its meshes.
  void RecreateRenderSystem() {
    targets.clear();
    renderSystem.reset();
    renderSystem.emplace( registry, *windows, config );
    CreateMeshes();
  }

  /// Creates the SQUARE and TRIANGLE meshes, as SetUp() does for each render system.
  void CreateMeshes() {
    renderSystem->UploadMesh( SQUARE, SQUARE_POSITIONS, SQUARE_INDICES );
    renderSystem->UploadMesh( TRIANGLE, TRIANGLE_POSITIONS, TRIANGLE_INDICES );
  }

  /// Returns the window's render target, making it on first use.
  SDLGPURenderTarget2D & Target( WindowID window ) {
    auto found = targets.find( window );
    if ( found == targets.end() ) found = targets.emplace( window, renderSystem->CreateWindowTarget( window ) ).first;
    return static_cast<SDLGPURenderTarget2D &>( *found->second );
  }

  /// Destroys the window's target, if it has one, and closes the window.
  void CloseWindow( WindowID window ) {
    targets.erase( window );
    windows->CloseWindow( window );
  }

  /// Opens a hidden window.
  WindowID OpenHidden( std::array<int32_t, 2> size = { 320, 240 } ) {
    return windows->OpenWindow( WindowDesc{ .title = "sdl_gpu_render_system_2d_test", .size = size, .hidden = true } );
  }

  /// Opens a window and shows it: SDL's Vulkan driver gives hidden windows no swapchain texture, so tests of what is made
  /// for one show the window.
  WindowID OpenShown( std::array<int32_t, 2> size = { 320, 240 } ) {
    const WindowID window = OpenHidden( size );
    windows->Show( window );
    SDL_PumpEvents();
    return window;
  }

  /// Renders frames into the window until its targets have its pixel size, for up to 10 frames, since the swapchain may
  /// follow the window a frame or two late. Returns whether they got there.
  bool RenderUntilTargetsFit( WindowID window ) {
    for ( int frame = 0; frame < 10; ++frame ) {
      SDL_PumpEvents();
      RenderFrame( window, {} );
      const std::array<int32_t, 2> pixels = windows->PixelSize( window );
      if ( Target( window ).TextureSize() == std::array{ static_cast<uint32_t>( pixels[0] ), static_cast<uint32_t>( pixels[1] ) } ) return true;
    }
    return false;
  }

  /// Renders one frame of the instances into the window.
  void RenderFrame( WindowID window, const std::vector<MeshInstance> & instances ) {
    renderSystem->BeginFrame();
    Target( window ).Render( View2D{ .zoom = 10 }, instances );
    renderSystem->EndFrame();
  }

  /// Renders the instances into an IMAGE_SIZE image through IMAGE_VIEW.
  std::vector<uint8_t> RenderImage( const std::vector<MeshInstance> & instances ) {
    return renderSystem->RenderToImage( { IMAGE_SIZE, IMAGE_SIZE }, IMAGE_VIEW, instances );
  }
};

/// Returns an opaque instance of the mesh.
MeshInstance Instance( MeshID mesh, std::array<float, 2> position, std::array<float, 2> scale, Pixel colour, float rotation = 0 ) {
  return MeshInstance{
    .position = position,
    .scale    = scale,
    .colour   = { colour[0] / 255.0f, colour[1] / 255.0f, colour[2] / 255.0f, colour[3] / 255.0f },
    .rotation = rotation,
    .mesh     = mesh,
  };
}

/// Returns a translucent instance of the mesh, unrotated, in RGB at the alpha.
MeshInstance Translucent( MeshID mesh, std::array<float, 2> position, std::array<float, 2> scale, std::array<float, 3> colour, float alpha ) {
  return MeshInstance{ .position = position, .scale = scale, .colour = { colour[0], colour[1], colour[2], alpha }, .rotation = 0, .mesh = mesh };
}

/// Expects the pixel's colour channels to be within 2 of the expected ones (blending rounds either way), and opaque.
void ExpectNear( Pixel actual, std::array<int, 3> expected ) {
  for ( size_t channel = 0; channel < 3; ++channel )
    EXPECT_NEAR( actual[channel], expected[channel], 2 ) << "channel " << channel;
  EXPECT_EQ( actual[3], 255 );
}

/// A few overlapping instances of both meshes, one rotated and one translucent.
const auto SOME_INSTANCES = std::vector<MeshInstance>{
  Instance( SQUARE, { 0, 0 }, { 4, 4 }, RED ),
  MeshInstance{ .position = { 1, 1 }, .scale = { 2, 3 }, .colour = { 0, 1, 0, 0.5f }, .rotation = 0.7f, .mesh = TRIANGLE },
  Instance( SQUARE, { -3, 2 }, { 1, 1 }, BLUE ),
};

/// Returns the pixel at ( x, y ), counted from the top-left, of an RGBA8 image of the given width.
Pixel PixelAt( const std::vector<uint8_t> & image, size_t width, int32_t x, int32_t y ) {
  const auto offset = ( static_cast<size_t>( y ) * width + static_cast<size_t>( x ) ) * BYTES_PER_PIXEL;
  return Pixel{ image[offset], image[offset + 1], image[offset + 2], image[offset + 3] };
}

/// Returns how many pixels of an RGBA8 image have a red channel strictly between 0 and 255: on a red shape over black,
/// the edge pixels that multisampling blends.
size_t CountPartialReds( const std::vector<uint8_t> & image ) {
  auto count = size_t{ 0 };
  for ( size_t offset = 0; offset < image.size(); offset += BYTES_PER_PIXEL )
    if ( image[offset] != 0 && image[offset] != 255 ) ++count;
  return count;
}

/// Returns the pixel of a RenderImage() image showing world position ( x, y ).
Pixel WorldPixel( const std::vector<uint8_t> & image, float x, float y ) {
  return PixelAt( image, IMAGE_SIZE, static_cast<int32_t>( ( x + 5 ) * 10 ), static_cast<int32_t>( ( 5 - y ) * 10 ) );
}

}

INSTANTIATE_TEST_SUITE_P( Drivers, SDLGPURenderSystem2DTest, ::testing::Values( "vulkan", "direct3d12" ), []( const auto & info ) { return info.param; } );

TEST( SDLGPURenderSystem2DDepthTest, GivesEachInstanceAnExactDecreasingDepth ) {
  constexpr double STEP = 1.0 / 16777216.0; // 2^-24.
  for ( const size_t index : { size_t{ 0 }, size_t{ 1 }, size_t{ 99'999 }, size_t{ 1'000'000 }, SDLGPURenderSystem2D::MAX_INSTANCES_PER_RENDER - 1 } )
    EXPECT_EQ( static_cast<double>( SDLGPURenderSystem2D::InstanceDepth( index ) ), 1.0 - static_cast<double>( index + 1 ) * STEP ) << index;

  EXPECT_LT( SDLGPURenderSystem2D::InstanceDepth( 0 ), 1.0f ); // In front of the clear depth.
  EXPECT_GE( SDLGPURenderSystem2D::InstanceDepth( SDLGPURenderSystem2D::MAX_INSTANCES_PER_RENDER - 1 ), 0.5f );
  EXPECT_GE( SDLGPURenderSystem2D::MAX_INSTANCES_PER_RENDER, 100'000u );
}

TEST( SDLGPURenderSystem2DDepthTest, KeepsDepthsApartInD24Unorm ) {
  // D24_UNORM stores depth d as d * ( 2^24 - 1 ), rounded to nearest (or, as Vulkan allows, towards zero): every pair of
  // neighbouring instances, and the first instance and the clear depth, must still differ.
  constexpr double MAX_UNORM = 16777215.0;
  const auto       stored    = []( size_t index, bool nearest ) {
    const double scaled = static_cast<double>( SDLGPURenderSystem2D::InstanceDepth( index ) ) * MAX_UNORM;
    return nearest ? std::round( scaled ) : std::floor( scaled );
  };

  for ( const bool nearest : { true, false } ) {
    EXPECT_LT( stored( 0, nearest ), MAX_UNORM );
    for ( size_t index = 1; index < SDLGPURenderSystem2D::MAX_INSTANCES_PER_RENDER; index += index < 1000 ? 1 : 997 )
      EXPECT_LT( stored( index, nearest ), stored( index - 1, nearest ) ) << index;
    const size_t last = SDLGPURenderSystem2D::MAX_INSTANCES_PER_RENDER - 1;
    EXPECT_LT( stored( last, nearest ), stored( last - 1, nearest ) );
  }
}

TEST_P( SDLGPURenderSystem2DTest, CreatesADeviceOnTheRequestedDriver ) {
  EXPECT_EQ( std::string{ renderSystem->DriverName() }, GetParam() );
  EXPECT_EQ( renderSystem->TargetCount(), 0u );
}

TEST_P( SDLGPURenderSystem2DTest, RendersFramesIntoAHiddenWindow ) {
  const WindowID window = OpenHidden();
  EXPECT_FALSE( Target( window ).IsClaimed() ); // Claimed lazily.

  for ( int frame = 0; frame < 3; ++frame )
    EXPECT_NO_THROW( RenderFrame( window, SOME_INSTANCES ) );
  EXPECT_TRUE( Target( window ).IsClaimed() );
}

TEST_P( SDLGPURenderSystem2DTest, RendersSeveralWindowsAndCamerasInOneFrame ) {
  const WindowID a = OpenHidden();
  const WindowID b = OpenHidden( { 200, 100 } );

  renderSystem->BeginFrame();
  Target( a ).Render( View2D{ .zoom = 10 }, SOME_INSTANCES );
  Target( b ).Render( View2D{ .zoom = 5 }, SOME_INSTANCES );
  Target( a ).Render( View2D{ .position = { 2, 0 }, .zoom = 20 }, std::vector<MeshInstance>{ SOME_INSTANCES[0] } );
  Target( b ).Render( View2D{}, std::vector<MeshInstance>{} );
  renderSystem->EndFrame();

  EXPECT_EQ( renderSystem->TargetCount(), 2u ); // One target per window.
  EXPECT_NE( &Target( a ), &Target( b ) );
  EXPECT_TRUE( Target( a ).IsClaimed() );
  EXPECT_TRUE( Target( b ).IsClaimed() );
}

TEST_P( SDLGPURenderSystem2DTest, RendersIntoMinimisedWindowsWithoutFailing ) {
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
    renderSystem->BeginFrame();
    EXPECT_NO_THROW( Target( claimedFirst ).Render( View2D{}, SOME_INSTANCES ) );
    EXPECT_NO_THROW( Target( minimisedFirst ).Render( View2D{}, SOME_INSTANCES ) );
    renderSystem->EndFrame();
  }

  for ( const WindowID window : { claimedFirst, minimisedFirst } )
    windows->Restore( window );
  SDL_PumpEvents();
  EXPECT_NO_THROW( RenderFrame( claimedFirst, SOME_INSTANCES ) );
  EXPECT_NO_THROW( RenderFrame( minimisedFirst, SOME_INSTANCES ) );
}

TEST_P( SDLGPURenderSystem2DTest, ReleasesAWindowsClaimWhenItsTargetIsDestroyed ) {
  const WindowID closing = OpenHidden();
  const WindowID staying = OpenHidden();
  RenderFrame( closing, SOME_INSTANCES );
  RenderFrame( staying, SOME_INSTANCES );
  ASSERT_EQ( renderSystem->TargetCount(), 2u );

  targets.erase( closing );
  EXPECT_EQ( renderSystem->TargetCount(), 1u );
  EXPECT_NO_THROW( windows->CloseWindow( closing ) );
  EXPECT_NO_THROW( RenderFrame( staying, SOME_INSTANCES ) );

  // A new window may reuse the closed one's slot; it gets a target of its own, claimed afresh.
  const WindowID reopened = OpenHidden();
  EXPECT_NO_THROW( RenderFrame( reopened, SOME_INSTANCES ) );
  EXPECT_EQ( renderSystem->TargetCount(), 2u );
  EXPECT_TRUE( Target( reopened ).IsClaimed() );
}

TEST_P( SDLGPURenderSystem2DTest, FailsToCloseAWindowThatStillHasATarget ) {
  const WindowID unclaimed = OpenHidden();
  Target( unclaimed );
  EXPECT_FAILURE( windows->CloseWindow( unclaimed ) ); // Even before it is first rendered.
  EXPECT_TRUE( windows->IsOpen( unclaimed ) );

  const WindowID window = OpenHidden();
  renderSystem->BeginFrame();
  Target( window ).Render( View2D{}, SOME_INSTANCES );
  EXPECT_FAILURE( windows->CloseWindow( window ) ); // During a frame that rendered it.
  renderSystem->EndFrame();
  EXPECT_FAILURE( windows->CloseWindow( window ) ); // And after it.
  EXPECT_TRUE( windows->IsOpen( window ) );

  CloseWindow( window ); // Its target goes first.
  CloseWindow( unclaimed );
  EXPECT_EQ( renderSystem->TargetCount(), 0u );
}

TEST_P( SDLGPURenderSystem2DTest, ReleasesEveryClaimWhenTheTargetsAndDeviceAreDestroyed ) {
  const WindowID a = OpenHidden();
  const WindowID b = OpenHidden();
  RenderFrame( a, SOME_INSTANCES );
  RenderFrame( b, SOME_INSTANCES );

  targets.clear();
  renderSystem.reset();

  // The windows outlive the render system and close normally; a new render system can claim them again.
  windows->CloseWindow( a );
  renderSystem.emplace( registry, *windows, config );
  CreateMeshes();
  EXPECT_NO_THROW( RenderFrame( b, SOME_INSTANCES ) );
}

TEST_P( SDLGPURenderSystem2DTest, FailsOutsideAFrame ) {
  const WindowID window = OpenHidden();
  EXPECT_FAILURE( Target( window ).Render( View2D{}, SOME_INSTANCES ) );
  EXPECT_FAILURE( renderSystem->EndFrame() );

  renderSystem->BeginFrame();
  EXPECT_FAILURE( renderSystem->BeginFrame() );
  renderSystem->EndFrame();
  EXPECT_FAILURE( renderSystem->RenderToImage( { 0, 4 }, View2D{}, SOME_INSTANCES ) );
}

TEST_P( SDLGPURenderSystem2DTest, FailsToMakeATargetForAClosedWindow ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Closed windows are only detected when ID generations are enabled.";

  const WindowID window = OpenHidden();
  CloseWindow( window );
  EXPECT_FAILURE( renderSystem->CreateWindowTarget( window ) );
}

TEST_P( SDLGPURenderSystem2DTest, FailsForInvalidMeshesAndIDs ) {
  EXPECT_FAILURE( renderSystem->UploadMesh( 0, SQUARE_POSITIONS, SQUARE_INDICES ) );
  EXPECT_FAILURE( renderSystem->UploadMesh( SQUARE, SQUARE_POSITIONS, SQUARE_INDICES ) );
  EXPECT_FAILURE( renderSystem->UploadMesh( MeshIDAllocator::MakeID( 1, 1 ), SQUARE_POSITIONS, SQUARE_INDICES ) ); // SQUARE's slot.
  EXPECT_FAILURE( renderSystem->UploadMesh( 3, Positions{}, SQUARE_INDICES ) );
  EXPECT_FAILURE( renderSystem->UploadMesh( 3, SQUARE_POSITIONS, Indices{ 0, 1 } ) );
  EXPECT_FAILURE( renderSystem->UploadMesh( 3, SQUARE_POSITIONS, Indices{ 0, 1, 4 } ) );
  EXPECT_FAILURE( renderSystem->DiscardMesh( 3 ) );
  EXPECT_FAILURE( RenderImage( { Instance( 3, { 0, 0 }, { 1, 1 }, RED ) } ) );
}

TEST_P( SDLGPURenderSystem2DTest, FailsForStaleMeshIDs ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  EXPECT_FAILURE( renderSystem->DiscardMesh( MeshIDAllocator::MakeID( 1, 1 ) ) ); // SQUARE's slot, at another generation.
}

TEST_P( SDLGPURenderSystem2DTest, RendersARectangleAndATriangleIntoAnImage ) {
  const auto view      = View2D{ .position = { 0, 0 }, .zoom = 10, .clearColour = { 0, 0, 1, 1 } };
  const auto instances = std::vector<MeshInstance>{
    Instance( SQUARE, { 0, 2.5f }, { 10, 5 }, RED ),                                                            // The top half, red.
    MeshInstance{ .position = { 2.5f, 2.5f }, .scale = { 5, 5 }, .colour = { 0, 1, 0, 0.5f }, .mesh = SQUARE }, // Half-green over its top-right quarter.
    Instance( TRIANGLE, { 0, -2.5f }, { 2, 2 }, GREEN ),                                                        // In the bottom half.
  };

  const std::vector<uint8_t> image = renderSystem->RenderToImage( { IMAGE_SIZE, IMAGE_SIZE }, view, instances );
  ASSERT_EQ( image.size(), IMAGE_SIZE * IMAGE_SIZE * BYTES_PER_PIXEL );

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

TEST_P( SDLGPURenderSystem2DTest, DrawsInterleavedMeshesInOrderWithOneIndirectDraw ) {
  // Square, square, triangle, square: three draw commands, the first for two instances and the last starting at the
  // fourth. Each instance covers the centre of the one before, so a wrong first instance shows the wrong colour.
  const auto instances = std::vector<MeshInstance>{
    Instance( SQUARE, { 0, 0 }, { 10, 10 }, RED ),
    Instance( SQUARE, { -4, 4 }, { 1, 1 }, BLUE ),
    Instance( TRIANGLE, { 0, 0 }, { 4, 4 }, GREEN ),
    Instance( SQUARE, { 0, 0 }, { 2, 2 }, BLUE ),
  };

  const std::vector<uint8_t> image = RenderImage( instances );

  EXPECT_EQ( renderSystem->LastDrawCount(), 1u );
  EXPECT_EQ( WorldPixel( image, 4.5f, -4.5f ), RED );
  EXPECT_EQ( WorldPixel( image, -4, 4 ), BLUE );
  EXPECT_EQ( WorldPixel( image, 0, -3 ), GREEN );
  EXPECT_EQ( WorldPixel( image, 0, 0 ), BLUE );
}

TEST_P( SDLGPURenderSystem2DTest, FollowsTheViewScaleAndRotation ) {
  // The camera at ( 10, 0 ) puts an instance there at the image's centre. Rotating an 8 x 2 square a quarter turn
  // makes it 2 wide and 8 tall.
  const auto view      = View2D{ .position = { 10, 0 }, .zoom = 10, .clearColour = { 0, 0, 0, 1 } };
  const auto instances = std::vector<MeshInstance>{
    Instance( SQUARE, { 10, 0 }, { 8, 2 }, { 255, 255, 255, 255 }, 1.5707964f ),
  };

  const std::vector<uint8_t> image = renderSystem->RenderToImage( { IMAGE_SIZE, IMAGE_SIZE }, view, instances );

  EXPECT_EQ( PixelAt( image, IMAGE_SIZE, 50, 15 ), ( Pixel{ 255, 255, 255, 255 } ) ); // Above the centre, inside.
  EXPECT_EQ( PixelAt( image, IMAGE_SIZE, 50, 85 ), ( Pixel{ 255, 255, 255, 255 } ) ); // Below the centre, inside.
  EXPECT_EQ( PixelAt( image, IMAGE_SIZE, 80, 50 ), BLACK );                           // Right of the centre, outside.
}

TEST_P( SDLGPURenderSystem2DTest, CullsClockwiseTriangles ) {
  renderSystem->UploadMesh( 3, TRIANGLE_POSITIONS, CLOCKWISE_INDICES );

  const std::vector<uint8_t> image = RenderImage( {
    Instance( TRIANGLE, { -2.5f, 0 }, { 2, 2 }, GREEN ),
    Instance( 3, { 2.5f, 0 }, { 2, 2 }, RED ),
  } );

  EXPECT_EQ( WorldPixel( image, -2.5f, 0 ), GREEN ); // Counter-clockwise: drawn.
  EXPECT_EQ( WorldPixel( image, 2.5f, 0 ), BLACK );  // Clockwise: culled.
}

TEST_P( SDLGPURenderSystem2DTest, DrawsMirroredInstancesFrontFaces ) {
  renderSystem->UploadMesh( 3, CORNER_POSITIONS, TRIANGLE_INDICES );
  renderSystem->UploadMesh( 4, CORNER_POSITIONS, CLOCKWISE_INDICES );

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

TEST_P( SDLGPURenderSystem2DTest, KeepsTheOrderAcrossMirroredAndUnmirroredInstances ) {
  const auto instances = std::vector<MeshInstance>{
    Instance( SQUARE, { 0, 0 }, { 10, 10 }, RED ),
    Instance( SQUARE, { 0, 0 }, { -8, 8 }, GREEN ),
    Instance( TRIANGLE, { 0, 0 }, { -1, 1 }, BLUE ),
    Instance( SQUARE, { 0, 0 }, { 1, 1 }, RED ),
  };

  const std::vector<uint8_t> image = RenderImage( instances );

  // All opaque, so grouped: the unmirrored squares are one command, the mirrored square and triangle two more, and each
  // mirroring is one indirect draw.
  EXPECT_EQ( renderSystem->LastDrawCount(), 2u );
  EXPECT_EQ( renderSystem->LastCommandCount(), 3u );
  EXPECT_EQ( WorldPixel( image, 4.5f, 4.5f ), RED );
  EXPECT_EQ( WorldPixel( image, 3, 3 ), GREEN );
  EXPECT_EQ( WorldPixel( image, 0, -0.75f ), BLUE );
  EXPECT_EQ( WorldPixel( image, 0, 0 ), RED );

  RenderImage( std::vector<MeshInstance>{} );
  EXPECT_EQ( renderSystem->LastDrawCount(), 0u );
}

TEST_P( SDLGPURenderSystem2DTest, GroupsInterleavedOpaqueMeshesIntoOneCommandEach ) {
  // Squares and triangles alternate, each over the one before; grouped by mesh, they still stack in order.
  const auto instances = std::vector<MeshInstance>{
    Instance( SQUARE, { 0, 0 }, { 10, 10 }, RED ),
    Instance( TRIANGLE, { 0, 0 }, { 4, 4 }, GREEN ),
    Instance( SQUARE, { 0, 0 }, { 2, 2 }, BLUE ),
    Instance( TRIANGLE, { 0, 0 }, { 0.5f, 0.5f }, WHITE ),
    Instance( SQUARE, { 3, 3 }, { 1, 1 }, GREEN ),
    Instance( TRIANGLE, { -3, 3 }, { 0.5f, 0.5f }, BLUE ),
  };

  const std::vector<uint8_t> image = RenderImage( instances );

  EXPECT_EQ( renderSystem->LastCommandCount(), 2u );
  EXPECT_EQ( renderSystem->LastDrawCount(), 1u );
  EXPECT_EQ( WorldPixel( image, 4.5f, -4.5f ), RED );
  EXPECT_EQ( WorldPixel( image, 0, -1.5f ), GREEN ); // In the big triangle, below the blue square.
  EXPECT_EQ( WorldPixel( image, 0.75f, 0.75f ), BLUE );
  EXPECT_EQ( WorldPixel( image, 0, 0 ), WHITE );
  EXPECT_EQ( WorldPixel( image, 3, 3 ), GREEN );
  EXPECT_EQ( WorldPixel( image, -3, 3 ), BLUE );
}

TEST_P( SDLGPURenderSystem2DTest, DrawsLaterOpaqueInstancesOnTop ) {
  // Two squares of one mesh overlap in the middle; whichever comes later covers it, though the opaque pass draws them
  // in the other order.
  const MeshInstance left  = Instance( SQUARE, { -1, 0 }, { 4, 4 }, RED );
  const MeshInstance right = Instance( SQUARE, { 1, 0 }, { 4, 4 }, GREEN );

  const std::vector<uint8_t> greenOnTop = RenderImage( { left, right } );
  EXPECT_EQ( renderSystem->LastCommandCount(), 1u );
  EXPECT_EQ( WorldPixel( greenOnTop, -2.5f, 0 ), RED );
  EXPECT_EQ( WorldPixel( greenOnTop, 0, 0 ), GREEN );
  EXPECT_EQ( WorldPixel( greenOnTop, 2.5f, 0 ), GREEN );

  const std::vector<uint8_t> redOnTop = RenderImage( { right, left } );
  EXPECT_EQ( WorldPixel( redOnTop, 0, 0 ), RED );
  EXPECT_EQ( WorldPixel( redOnTop, 2.5f, 0 ), GREEN );
}

TEST_P( SDLGPURenderSystem2DTest, BlendsTranslucentInstancesOverOpaqueOnes ) {
  const std::vector<uint8_t> image = RenderImage( {
    Instance( SQUARE, { 0, 0 }, { 4, 4 }, RED ),
    Translucent( SQUARE, { 2, 0 }, { 4, 4 }, { 0, 1, 0 }, 0.5f ),
  } );

  // One pass each.
  EXPECT_EQ( renderSystem->LastCommandCount(), 2u );
  EXPECT_EQ( renderSystem->LastDrawCount(), 2u );
  EXPECT_EQ( WorldPixel( image, -1.5f, 0 ), RED );
  ExpectNear( WorldPixel( image, 1, 0 ), { 128, 128, 0 } ); // Half green over red.
  ExpectNear( WorldPixel( image, 3, 0 ), { 0, 128, 0 } );   // Half green over black.
}

TEST_P( SDLGPURenderSystem2DTest, CoversTranslucentInstancesWithLaterOpaqueOnes ) {
  // The opaque square comes later, so it is on top though it is drawn first.
  const std::vector<uint8_t> image = RenderImage( {
    Translucent( SQUARE, { 2, 0 }, { 4, 4 }, { 0, 1, 0 }, 0.5f ),
    Instance( SQUARE, { 0, 0 }, { 4, 4 }, RED ),
  } );

  EXPECT_EQ( WorldPixel( image, 1, 0 ), RED );
  ExpectNear( WorldPixel( image, 3, 0 ), { 0, 128, 0 } );
}

TEST_P( SDLGPURenderSystem2DTest, BlendsTranslucentInstancesInOrder ) {
  // Half green then half red: red at half, green at a quarter. The other order swaps them.
  const MeshInstance green = Translucent( SQUARE, { 0, 0 }, { 4, 4 }, { 0, 1, 0 }, 0.5f );
  const MeshInstance red   = Translucent( TRIANGLE, { 0, 0 }, { 2, 2 }, { 1, 0, 0 }, 0.5f );

  const std::vector<uint8_t> redOnTop = RenderImage( { green, red } );
  EXPECT_EQ( renderSystem->LastCommandCount(), 2u );
  EXPECT_EQ( renderSystem->LastDrawCount(), 1u );
  ExpectNear( WorldPixel( redOnTop, 0, 0 ), { 128, 64, 0 } );
  ExpectNear( WorldPixel( redOnTop, -1.5f, 1.5f ), { 0, 128, 0 } );

  const std::vector<uint8_t> greenOnTop = RenderImage( { red, green } );
  ExpectNear( WorldPixel( greenOnTop, 0, 0 ), { 64, 128, 0 } );

  // Translucent runs of one mesh merge into one command.
  RenderImage( { green, green, red, red, green } );
  EXPECT_EQ( renderSystem->LastCommandCount(), 3u );
}

TEST_P( SDLGPURenderSystem2DTest, DrawsMirroredInstancesInBothPasses ) {
  renderSystem->UploadMesh( 3, CORNER_POSITIONS, TRIANGLE_INDICES );
  renderSystem->UploadMesh( 4, CORNER_POSITIONS, CLOCKWISE_INDICES );

  // Mirrored in x, the opaque corner covers x from -4 to 0 and y from 0 to 4; mirrored in y, the translucent one covers
  // x from 0 to 4 and y from -4 to 0. The clockwise mesh is culled in both passes, though mirrored.
  const std::vector<uint8_t> image = RenderImage( {
    Instance( 3, { 0, 0 }, { -4, 4 }, GREEN ),
    Translucent( 3, { 0, 0 }, { 4, -4 }, { 0, 0, 1 }, 0.5f ),
    Instance( 4, { 0, 0 }, { 4, -4 }, RED ),
    Translucent( 4, { 0, 0 }, { -4, 4 }, { 1, 0, 0 }, 0.5f ),
  } );

  EXPECT_EQ( WorldPixel( image, -1, 1 ), GREEN );
  ExpectNear( WorldPixel( image, 1, -1 ), { 0, 0, 128 } );
  EXPECT_EQ( WorldPixel( image, 1, 1 ), BLACK );
  EXPECT_EQ( WorldPixel( image, -1, -1 ), BLACK );
  EXPECT_EQ( renderSystem->LastDrawCount(), 2u ); // The mirrored pipeline of each pass.
}

TEST_P( SDLGPURenderSystem2DTest, MakesTargetsSizedToTheSwapchainAndRemakesThemOnResize ) {
  const WindowID window = OpenShown( { 320, 240 } );
  EXPECT_FALSE( Target( window ).TextureSize() ); // Not drawn yet.
  EXPECT_TRUE( RenderUntilTargetsFit( window ) );

  windows->SetSize( window, { 200, 150 } );
  EXPECT_TRUE( RenderUntilTargetsFit( window ) );
  EXPECT_EQ( Target( window ).TextureSize(), ( std::array<uint32_t, 2>{ 200, 150 } ) );

  windows->SetSize( window, { 400, 300 } );
  EXPECT_TRUE( RenderUntilTargetsFit( window ) );
}

TEST_P( SDLGPURenderSystem2DTest, KeepsOtherWindowsTexturesWhenOneCloses ) {
  const WindowID closing = OpenShown();
  const WindowID staying = OpenShown();
  ASSERT_TRUE( RenderUntilTargetsFit( closing ) );
  ASSERT_TRUE( RenderUntilTargetsFit( staying ) );

  CloseWindow( closing );
  EXPECT_EQ( renderSystem->TargetCount(), 1u );
  EXPECT_TRUE( Target( staying ).TextureSize() );
  EXPECT_NO_THROW( RenderFrame( staying, SOME_INSTANCES ) );
}

TEST_P( SDLGPURenderSystem2DTest, DefaultsTo4xMSAA ) {
  EXPECT_EQ( renderSystem->SampleCount(), 4u );
}

TEST_P( SDLGPURenderSystem2DTest, DrawsAtEverySampleCount ) {
  // A rotated square, opaque, under a translucent one: correct inside at any count, the count never above the request.
  for ( const uint32_t samples : { 1u, 2u, 4u, 8u } ) {
    SetSamples( samples );
    EXPECT_LE( renderSystem->SampleCount(), samples );
    EXPECT_GE( renderSystem->SampleCount(), 1u );

    const std::vector<uint8_t> image = RenderImage( {
      Instance( SQUARE, { 0, 0 }, { 6, 6 }, RED, 0.3f ),
      Translucent( SQUARE, { 0, 0 }, { 2, 2 }, { 0, 1, 0 }, 0.5f ),
    } );
    EXPECT_EQ( WorldPixel( image, 2, 0 ), RED ) << samples;
    ExpectNear( WorldPixel( image, 0, 0 ), { 128, 128, 0 } );
    EXPECT_EQ( WorldPixel( image, -4.5f, 4.5f ), BLACK ) << samples;
  }
}

TEST_P( SDLGPURenderSystem2DTest, BlendsEdgePixelsWithMSAA ) {
  ASSERT_EQ( renderSystem->SampleCount(), 4u );

  // The square's left edge at x = 0.025 crosses pixel column 50 a quarter of the way in, so some of its samples are
  // inside and some outside; its sloped edges, rotated, cross many pixels part way.
  const auto edge    = std::vector{ Instance( SQUARE, { 2.025f, 0 }, { 4, 4 }, RED ) };
  const auto rotated = std::vector{ Instance( SQUARE, { 0, 0 }, { 6, 6 }, RED, 0.3f ) };

  const Pixel blended = PixelAt( RenderImage( edge ), IMAGE_SIZE, 50, 50 );
  EXPECT_GT( blended[0], 0 );
  EXPECT_LT( blended[0], 255 );
  EXPECT_EQ( PixelAt( RenderImage( edge ), IMAGE_SIZE, 48, 50 ), BLACK );
  EXPECT_EQ( PixelAt( RenderImage( edge ), IMAGE_SIZE, 52, 50 ), RED );
  EXPECT_GT( CountPartialReds( RenderImage( rotated ) ), 50u );
}

TEST_P( SDLGPURenderSystem2DTest, DrawsHardEdgesWithoutMSAA ) {
  SetSamples( 1 );
  ASSERT_EQ( renderSystem->SampleCount(), 1u );

  // Column 50's centre, x = 0.05, is inside the square, so the pixel is wholly red; every pixel is red or black.
  EXPECT_EQ( PixelAt( RenderImage( { Instance( SQUARE, { 2.025f, 0 }, { 4, 4 }, RED ) } ), IMAGE_SIZE, 50, 50 ), RED );
  EXPECT_EQ( CountPartialReds( RenderImage( { Instance( SQUARE, { 0, 0 }, { 6, 6 }, RED, 0.3f ) } ) ), 0u );
}

TEST_P( SDLGPURenderSystem2DTest, RemakesTargetsOnResizeAtEverySampleCount ) {
  for ( const uint32_t samples : { 1u, 8u } ) {
    SetSamples( samples );
    const WindowID window = OpenShown( { 160, 120 } );
    EXPECT_TRUE( RenderUntilTargetsFit( window ) ) << samples;

    windows->SetSize( window, { 240, 100 } );
    EXPECT_TRUE( RenderUntilTargetsFit( window ) ) << samples;

    // Several Render() calls into the window in one frame load and resolve the same samples.
    renderSystem->BeginFrame();
    EXPECT_NO_THROW( Target( window ).Render( View2D{ .zoom = 10 }, SOME_INSTANCES ) );
    EXPECT_NO_THROW( Target( window ).Render( View2D{ .zoom = 20 }, SOME_INSTANCES ) );
    renderSystem->EndFrame();

    CloseWindow( window );
  }
}

TEST_P( SDLGPURenderSystem2DTest, GrowsItsBuffersForManyMeshesAndInstances ) {
  const WindowID window = OpenHidden();
  RenderFrame( window, SOME_INSTANCES );

  // 1000 more meshes, each a square of its own size, so the geometry buffers regrow between frames.
  constexpr uint32_t MESHES = 1000;
  for ( uint32_t i = 0; i < MESHES; ++i ) {
    const float half = 0.01f * static_cast<float>( i + 1 );
    renderSystem->UploadMesh( 3 + i, Positions{ { -half, -half }, { half, -half }, { -half, half }, { half, half } }, SQUARE_INDICES );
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

TEST_P( SDLGPURenderSystem2DTest, DestroysAndRecreatesMeshes ) {
  const WindowID window = OpenHidden();
  RenderFrame( window, SOME_INSTANCES );

  // The triangle's slot gets a square under a new ID.
  renderSystem->DiscardMesh( TRIANGLE );
  const MeshID square = MeshIDAllocator::MakeID( MeshIDAllocator::IndexOf( TRIANGLE ), 1 );
  renderSystem->UploadMesh( square, SQUARE_POSITIONS, SQUARE_INDICES );

  const std::vector<uint8_t> image = RenderImage( { Instance( square, { 0, 0 }, { 4, 4 }, GREEN ) } );
  EXPECT_EQ( WorldPixel( image, 0, 1.5f ), GREEN ); // Where the triangle's slope would not reach.
  EXPECT_EQ( WorldPixel( image, -1.5f, 1.5f ), GREEN );

  // Destroying a mesh mid-frame does not disturb what is already drawn; the geometry is compacted and drawn again.
  renderSystem->BeginFrame();
  Target( window ).Render( View2D{ .zoom = 10 }, std::vector{ Instance( SQUARE, { 0, 0 }, { 2, 2 }, RED ), Instance( square, { 1, 1 }, { 1, 1 }, GREEN ) } );
  renderSystem->DiscardMesh( SQUARE );
  Target( window ).Render( View2D{ .zoom = 10 }, std::vector{ Instance( square, { 0, 0 }, { 1, 1 }, BLUE ) } );
  renderSystem->EndFrame();

  const std::vector<uint8_t> after = RenderImage( { Instance( square, { 0, 0 }, { 4, 4 }, BLUE ) } );
  EXPECT_EQ( WorldPixel( after, -1.5f, 1.5f ), BLUE );
  EXPECT_EQ( WorldPixel( after, 2.5f, 2.5f ), BLACK );
}

TEST_P( SDLGPURenderSystem2DTest, FailsForInstancesOfAStaleMeshID ) {
  if constexpr ( !skye::ID_GENERATIONS )
    GTEST_SKIP() << "Stale IDs are only detected when ID generations are enabled.";

  renderSystem->DiscardMesh( TRIANGLE );
  renderSystem->UploadMesh( MeshIDAllocator::MakeID( MeshIDAllocator::IndexOf( TRIANGLE ), 1 ), SQUARE_POSITIONS, SQUARE_INDICES );
  EXPECT_FAILURE( RenderImage( { Instance( TRIANGLE, { 0, 0 }, { 1, 1 }, RED ) } ) );
}

TEST_P( SDLGPURenderSystem2DTest, DoesNotGrowItsStorageWithRepeatedCreateAndDestroy ) {
  const WindowID window = OpenHidden();
  const size_t   before = renderSystem->StoredVertexCount();

  for ( uint32_t generation = 0; generation < 200; ++generation ) {
    const MeshID mesh = MeshIDAllocator::MakeID( 3, generation );
    renderSystem->UploadMesh( mesh, TRIANGLE_POSITIONS, TRIANGLE_INDICES );
    RenderFrame( window, { Instance( mesh, { 0, 0 }, { 1, 1 }, RED ), Instance( SQUARE, { 1, 1 }, { 1, 1 }, BLUE ) } );
    renderSystem->DiscardMesh( mesh );
    EXPECT_LE( renderSystem->StoredVertexCount(), 2 * before + TRIANGLE_POSITIONS.size() );
  }

  // The meshes that stayed are intact after every compaction.
  const std::vector<uint8_t> image = RenderImage( { Instance( SQUARE, { 0, 0 }, { 2, 2 }, RED ), Instance( TRIANGLE, { 3, 3 }, { 1, 1 }, GREEN ) } );
  EXPECT_EQ( WorldPixel( image, 0, 0 ), RED );
  EXPECT_EQ( WorldPixel( image, 3, 3 ), GREEN );
  EXPECT_EQ( WorldPixel( image, -3, -3 ), BLACK );
}

namespace {

/// Returns the key of the antialiasing choice with the samples per pixel.
std::string_view AntialiasingKey( uint32_t samples ) {
  return std::ranges::find( SDLGPURenderSystem2D::ANTIALIASING_CHOICES, samples, &SDLGPURenderSystem2D::AntialiasingChoice::samples )->key;
}

/// Returns a config file's contents that saves the antialiasing choice with the key.
std::string SavedAntialiasing( std::string_view key ) {
  return std::format( "{} = {}\n", SDLGPURenderSystem2D::ANTIALIASING_KEY, key );
}

/// Returns the antialiasing option's choices.
const std::vector<skye::MenuText> & AntialiasingChoices( skye::Options & options ) {
  return std::get<ChoiceDomain>( options.Descriptors()[SDLGPURenderSystem2D::ANTIALIASING].domain ).choices;
}

/// Returns the antialiasing choice with the key, or nothing if it is not offered.
std::optional<OptionChoice> AntialiasingChoice( skye::Options & options, std::string_view key ) {
  const std::vector<skye::MenuText> & choices = AntialiasingChoices( options );
  for ( uint32_t index = 0; index < choices.size(); ++index )
    if ( choices[index].key == key ) return OptionChoice{ index };
  return std::nullopt;
}

/// Returns whether every format the device draws at once can be multisampled at the count, asked of a device of its
/// own on the current driver.
bool DeviceSupportsSamples( uint32_t samples ) {
  SDL_GPUDevice * device = SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, false, nullptr );
  if ( device == nullptr ) return false;

  const auto count     = samples == 2 ? SDL_GPU_SAMPLECOUNT_2 : samples == 4 ? SDL_GPU_SAMPLECOUNT_4
                                                                             : SDL_GPU_SAMPLECOUNT_8;
  const auto depth     = SDL_GPUTextureSupportsFormat( device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET )
                           ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                           : SDL_GPU_TEXTUREFORMAT_D24_UNORM;
  auto       supported = true;
  for ( const SDL_GPUTextureFormat format : { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM, depth } )
    supported = supported && SDL_GPUTextureSupportsSampleCount( device, format, count );
  SDL_DestroyGPUDevice( device );
  return supported;
}

/// A rotated red square, whose sloped edges multisampling blends.
const auto ROTATED_SQUARE = std::vector{ Instance( SQUARE, { 0, 0 }, { 6, 6 }, RED, 0.3f ) };

}

TEST_P( SDLGPURenderSystem2DTest, DescribesItsOptions ) {
  skye::Options & options = renderSystem->GetOptions();
  EXPECT_EQ( renderSystem->BackendID(), SDLGPURenderSystem2D::BACKEND_ID );
  ASSERT_EQ( options.Descriptors().size(), 2u );

  const skye::OptionDescriptor & antialiasing = options.Descriptors()[SDLGPURenderSystem2D::ANTIALIASING];
  EXPECT_EQ( antialiasing.text, ( skye::MenuText{ .key = std::string{ SDLGPURenderSystem2D::ANTIALIASING_KEY }, .label = std::string{ SDLGPURenderSystem2D::ANTIALIASING_LABEL } } ) );
  EXPECT_NO_THROW( skye::ValidateDescriptor( antialiasing ) );
  EXPECT_EQ( skye::FindOption( options, SDLGPURenderSystem2D::ANTIALIASING_KEY ), SDLGPURenderSystem2D::ANTIALIASING );

  const skye::OptionDescriptor & vsync = options.Descriptors()[SDLGPURenderSystem2D::VSYNC];
  EXPECT_EQ( vsync.text, ( skye::MenuText{ .key = std::string{ SDLGPURenderSystem2D::VSYNC_KEY }, .label = std::string{ SDLGPURenderSystem2D::VSYNC_LABEL } } ) );
  EXPECT_EQ( vsync.domain, skye::OptionDomain{ skye::BoolDomain{} } );
  EXPECT_EQ( vsync.defaultValue, skye::OptionValue{ true } );
  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ true } );
  EXPECT_EQ( skye::FindOption( options, SDLGPURenderSystem2D::VSYNC_KEY ), SDLGPURenderSystem2D::VSYNC );

  // Off always comes first; the rest are MSAA counts in increasing order, each labelled.
  const std::vector<skye::MenuText> & choices = AntialiasingChoices( options );
  ASSERT_FALSE( choices.empty() );
  EXPECT_EQ( choices[0], ( skye::MenuText{ .key = std::string{ OFF.key }, .label = std::string{ OFF.label } } ) );
  for ( size_t index = 1; index < choices.size(); ++index )
    EXPECT_LT( SamplesOf( choices[index - 1].key ), SamplesOf( choices[index].key ) );
  for ( const SDLGPURenderSystem2D::AntialiasingChoice & expected : SDLGPURenderSystem2D::ANTIALIASING_CHOICES )
    if ( const auto offered = AntialiasingChoice( options, expected.key ) )
      EXPECT_EQ( choices[offered->index].label, expected.label );
}

TEST_P( SDLGPURenderSystem2DTest, OffersOnlySampleCountsTheGPUSupports ) {
  skye::Options & options = renderSystem->GetOptions();
  for ( const uint32_t samples : { 2u, 4u, 8u } )
    EXPECT_EQ( AntialiasingChoice( options, AntialiasingKey( samples ) ).has_value(), DeviceSupportsSamples( samples ) ) << samples;

  // Each one offered draws, at exactly its count.
  const std::vector<skye::MenuText> & choices = AntialiasingChoices( options );
  for ( uint32_t index = 0; index < choices.size(); ++index ) {
    options.Set( SDLGPURenderSystem2D::ANTIALIASING, OptionChoice{ index } );
    EXPECT_EQ( renderSystem->SampleCount(), SamplesOf( choices[index].key ) );

    const std::vector<uint8_t> image = RenderImage( ROTATED_SQUARE );
    EXPECT_EQ( WorldPixel( image, 0, 0 ), RED ) << choices[index].key;
    EXPECT_EQ( WorldPixel( image, -4.5f, 4.5f ), BLACK ) << choices[index].key;
  }
}

TEST_P( SDLGPURenderSystem2DTest, DefaultsToMSAA4OrTheMostBelowIt ) {
  skye::Options &                     options = renderSystem->GetOptions();
  const std::vector<skye::MenuText> & choices = AntialiasingChoices( options );
  const auto &                        initial = std::get<OptionChoice>( options.Descriptors()[SDLGPURenderSystem2D::ANTIALIASING].defaultValue );

  // The default is the last choice with at most 4 samples.
  auto expected = uint32_t{ 0 };
  for ( uint32_t index = 0; index < choices.size(); ++index )
    if ( SamplesOf( choices[index].key ) <= 4 ) expected = index;
  EXPECT_EQ( initial.index, expected );
  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::ANTIALIASING ), skye::OptionValue{ initial } );
  EXPECT_EQ( renderSystem->SampleCount(), SamplesOf( choices[expected].key ) );
}

TEST_P( SDLGPURenderSystem2DTest, ChangesAntialiasingBetweenFrames ) {
  skye::Options &                   options = renderSystem->GetOptions();
  const std::optional<OptionChoice> msaa    = AntialiasingChoice( options, AntialiasingKey( 4 ) );
  if ( !msaa ) GTEST_SKIP() << "No MSAA 4x here.";
  const OptionChoice off = *AntialiasingChoice( options, OFF.key );

  // A window drawn at one count keeps drawing, remade, at the next.
  const WindowID window = OpenShown();
  ASSERT_TRUE( RenderUntilTargetsFit( window ) );

  options.Set( SDLGPURenderSystem2D::ANTIALIASING, off );
  EXPECT_EQ( renderSystem->SampleCount(), 1u );
  EXPECT_EQ( CountPartialReds( RenderImage( ROTATED_SQUARE ) ), 0u );
  EXPECT_TRUE( RenderUntilTargetsFit( window ) );

  options.Set( SDLGPURenderSystem2D::ANTIALIASING, *msaa );
  EXPECT_EQ( renderSystem->SampleCount(), 4u );
  EXPECT_GT( CountPartialReds( RenderImage( ROTATED_SQUARE ) ), 50u );
  EXPECT_TRUE( RenderUntilTargetsFit( window ) );
}

TEST_P( SDLGPURenderSystem2DTest, DefersChangesMadeDuringAFrameUntilItEnds ) {
  skye::Options & options = renderSystem->GetOptions();
  const auto      off     = *AntialiasingChoice( options, OFF.key );
  const uint32_t  before  = renderSystem->SampleCount();
  if ( before == 1 ) GTEST_SKIP() << "No MSAA here.";

  const WindowID window = OpenHidden();
  renderSystem->BeginFrame();
  Target( window ).Render( View2D{ .zoom = 10 }, SOME_INSTANCES );
  options.Set( SDLGPURenderSystem2D::ANTIALIASING, off );
  options.Set( SDLGPURenderSystem2D::VSYNC, false );

  // Read back at once, but the frame finishes the way it started.
  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::ANTIALIASING ), skye::OptionValue{ off } );
  EXPECT_EQ( renderSystem->SampleCount(), before );
  EXPECT_NO_THROW( Target( window ).Render( View2D{ .zoom = 20 }, SOME_INSTANCES ) );
  renderSystem->EndFrame();

  EXPECT_EQ( renderSystem->SampleCount(), 1u );
  EXPECT_NO_THROW( RenderFrame( window, SOME_INSTANCES ) );
}

TEST_P( SDLGPURenderSystem2DTest, SwitchesVsyncOffAndOn ) {
  skye::Options & options = renderSystem->GetOptions();
  const WindowID  window  = OpenShown();
  ASSERT_TRUE( RenderUntilTargetsFit( window ) );
  EXPECT_EQ( Target( window ).WaitsForVsync(), true );
  EXPECT_EQ( Target( OpenHidden() ).WaitsForVsync(), std::nullopt ); // Not claimed yet.

  options.Set( SDLGPURenderSystem2D::VSYNC, false );
  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ false } );
  for ( int frame = 0; frame < 3; ++frame )
    EXPECT_NO_THROW( RenderFrame( window, SOME_INSTANCES ) );
  EXPECT_TRUE( Target( window ).WaitsForVsync().has_value() );

  // A window claimed while vsync is off gets the same treatment.
  const WindowID later = OpenShown();
  EXPECT_TRUE( RenderUntilTargetsFit( later ) );
  EXPECT_EQ( Target( later ).WaitsForVsync(), Target( window ).WaitsForVsync() );

  options.Set( SDLGPURenderSystem2D::VSYNC, true );
  EXPECT_NO_THROW( RenderFrame( window, SOME_INSTANCES ) );
  EXPECT_EQ( Target( window ).WaitsForVsync(), true );
  EXPECT_EQ( Target( later ).WaitsForVsync(), true );
}

TEST_P( SDLGPURenderSystem2DTest, FailsForInvalidOptionValues ) {
  skye::Options &         options = renderSystem->GetOptions();
  const skye::OptionValue before  = options.Get( SDLGPURenderSystem2D::ANTIALIASING );
  const auto              count   = static_cast<uint32_t>( AntialiasingChoices( options ).size() );
  const uint32_t          samples = renderSystem->SampleCount();

  EXPECT_FAILURE( options.Set( SDLGPURenderSystem2D::ANTIALIASING, OptionChoice{ count } ) );
  EXPECT_FAILURE( options.Set( SDLGPURenderSystem2D::ANTIALIASING, true ) );
  EXPECT_FAILURE( options.Set( SDLGPURenderSystem2D::ANTIALIASING, int64_t{ 4 } ) );
  EXPECT_FAILURE( options.Set( SDLGPURenderSystem2D::VSYNC, OptionChoice{ 0 } ) );
  EXPECT_FAILURE( options.Set( 2, true ) );
  EXPECT_FAILURE( options.Get( 2 ) );

  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::ANTIALIASING ), before );
  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ true } );
  EXPECT_EQ( renderSystem->SampleCount(), samples );
}

namespace {

/// Where the backend keeps its options in the storage.
constexpr std::string_view CONFIG_PATH = "config/graphics/sdl_gpu.ini";

/// Returns the samples per pixel of the antialiasing option's default.
uint32_t DefaultSamples( skye::Options & options ) {
  const auto & initial = std::get<OptionChoice>( options.Descriptors()[SDLGPURenderSystem2D::ANTIALIASING].defaultValue );
  return SamplesOf( AntialiasingChoices( options )[initial.index].key );
}

}

TEST_P( SDLGPURenderSystem2DTest, DrawsAWindowForOneRenderSystemAtATime ) {
  auto           otherStorage  = MockStorage{};
  auto           otherConfig   = ConfigManager{ otherStorage };
  auto           otherEntities = EntityRegistry{};
  auto           other         = SDLGPURenderSystem2D{ otherEntities, *windows, otherConfig };
  const WindowID window        = OpenHidden();
  const auto     camera        = registry.CreateEntity();
  const auto     otherCamera   = otherEntities.CreateEntity();
  renderSystem->AddComponent( camera, skye::gfx::Camera2D{ .window = window } );

  EXPECT_FAILURE( other.AddComponent( otherCamera, skye::gfx::Camera2D{ .window = window } ) );
  EXPECT_FAILURE( windows->CloseWindow( window ) );

  renderSystem->RemoveComponent<skye::gfx::Camera2D>( camera );
  EXPECT_NO_THROW( other.AddComponent( otherCamera, skye::gfx::Camera2D{ .window = window } ) );
}

TEST_P( SDLGPURenderSystem2DTest, IsMadeByItsChoice ) {
  auto otherStorage = MockStorage{};
  auto otherConfig  = ConfigManager{ otherStorage };
  auto entities     = EntityRegistry{};

  EXPECT_EQ( skye::sdl::SDL_GPU_RENDER_SYSTEM_2D.name, SDLGPURenderSystem2D::BACKEND_ID );

  const std::unique_ptr<skye::gfx::RenderSystem2D> made = skye::sdl::SDL_GPU_RENDER_SYSTEM_2D.create( entities, *windows, otherConfig );
  EXPECT_EQ( made->BackendID(), SDLGPURenderSystem2D::BACKEND_ID );
}

TEST_P( SDLGPURenderSystem2DTest, KeepsItsConfigInItsOwnFile ) {
  const std::string name = skye::gfx::GraphicsConfigName( SDLGPURenderSystem2D::BACKEND_ID );
  EXPECT_EQ( skye::gfx::GraphicsConfigName( renderSystem->BackendID() ), name );
  EXPECT_EQ( config.PathFor( name ), CONFIG_PATH );
  EXPECT_TRUE( config.IsTaken( name ) );
  EXPECT_TRUE( renderSystem->TakeConfigMessages().empty() );

  // One render system of a backend per config manager.
  auto otherRegistry = EntityRegistry{};
  EXPECT_FAILURE( ( SDLGPURenderSystem2D{ otherRegistry, *windows, config } ) );
}

TEST_P( SDLGPURenderSystem2DTest, UsesTheSavedOptionsFromConstruction ) {
  storage.PutFile( CONFIG_PATH, SavedAntialiasing( OFF.key ) + "vsync = false\n" );
  RecreateRenderSystem();

  skye::Options & options = renderSystem->GetOptions();
  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::ANTIALIASING ), skye::OptionValue{ *AntialiasingChoice( options, OFF.key ) } );
  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ false } );
  EXPECT_TRUE( renderSystem->TakeConfigMessages().empty() );

  // In use from the first frame.
  EXPECT_EQ( renderSystem->SampleCount(), 1u );
  EXPECT_EQ( CountPartialReds( RenderImage( ROTATED_SQUARE ) ), 0u );
  const WindowID window = OpenShown();
  EXPECT_TRUE( RenderUntilTargetsFit( window ) );
  EXPECT_TRUE( Target( window ).WaitsForVsync().has_value() );
}

TEST_P( SDLGPURenderSystem2DTest, UsesASavedSampleCountFromConstruction ) {
  if ( !DeviceSupportsSamples( 2 ) ) GTEST_SKIP() << "No MSAA 2x here.";
  storage.PutFile( CONFIG_PATH, SavedAntialiasing( AntialiasingKey( 2 ) ) );
  RecreateRenderSystem();

  EXPECT_EQ( renderSystem->SampleCount(), 2u );
  EXPECT_EQ( renderSystem->GetOptions().Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ true } );
  EXPECT_GT( CountPartialReds( RenderImage( ROTATED_SQUARE ) ), 0u );
}

TEST_P( SDLGPURenderSystem2DTest, KeepsTheDefaultsForInvalidOrUnsupportedSavedValues ) {
  // MSAA 16x is never offered; MSAA 8x stands in for it where the GPU lacks that too.
  const std::string unsupported{ DeviceSupportsSamples( 8 ) ? NEVER_OFFERED_KEY : AntialiasingKey( 8 ) };
  storage.PutFile( CONFIG_PATH, SavedAntialiasing( unsupported ) + "vsync = maybe\nshadows = high\n" );
  RecreateRenderSystem();

  skye::Options & options = renderSystem->GetOptions();
  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::ANTIALIASING ), options.Descriptors()[SDLGPURenderSystem2D::ANTIALIASING].defaultValue );
  EXPECT_EQ( options.Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ true } );
  EXPECT_EQ( renderSystem->SampleCount(), DefaultSamples( options ) );

  const std::vector<std::string> messages = renderSystem->TakeConfigMessages();
  ASSERT_EQ( messages.size(), 3u );
  EXPECT_TRUE( messages[0].contains( unsupported ) ) << messages[0];
  EXPECT_TRUE( messages[1].contains( "maybe" ) ) << messages[1];
  EXPECT_TRUE( messages[2].contains( "shadows" ) ) << messages[2];
  EXPECT_TRUE( renderSystem->TakeConfigMessages().empty() ); // Taken once.
}

TEST_P( SDLGPURenderSystem2DTest, ReportsAMalformedSavedLine ) {
  storage.PutFile( CONFIG_PATH, "this is not an entry\nvsync = false\n" );
  RecreateRenderSystem();

  EXPECT_EQ( renderSystem->GetOptions().Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ false } );
  const std::vector<std::string> messages = renderSystem->TakeConfigMessages();
  ASSERT_EQ( messages.size(), 1u );
  EXPECT_TRUE( messages[0].contains( CONFIG_PATH ) ) << messages[0];
}

TEST_P( SDLGPURenderSystem2DTest, SavesTheOptionsThatDifferFromTheDefaults ) {
  skye::Options & options = renderSystem->GetOptions();
  options.Set( SDLGPURenderSystem2D::VSYNC, false );
  ASSERT_TRUE( renderSystem->SaveConfig() );
  EXPECT_EQ( storage.FileContents( CONFIG_PATH ), "vsync = false\n" );

  const OptionChoice off = *AntialiasingChoice( options, OFF.key );
  if ( DefaultSamples( options ) == 1 ) GTEST_SKIP() << "No MSAA here, so off is the default.";
  options.Set( SDLGPURenderSystem2D::ANTIALIASING, off );
  ASSERT_TRUE( renderSystem->SaveConfig() );
  EXPECT_EQ( storage.FileContents( CONFIG_PATH ), SavedAntialiasing( OFF.key ) + "vsync = false\n" );

  // A new render system reads back what was saved.
  RecreateRenderSystem();
  EXPECT_EQ( renderSystem->GetOptions().Get( SDLGPURenderSystem2D::ANTIALIASING ), skye::OptionValue{ off } );
  EXPECT_EQ( renderSystem->GetOptions().Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ false } );
  EXPECT_EQ( renderSystem->SampleCount(), 1u );
}

TEST_P( SDLGPURenderSystem2DTest, RestoresTheDefaultsAndRemovesOnlyItsFile ) {
  storage.PutFile( "config/controls.ini", "jump = space\n" );
  storage.PutFile( CONFIG_PATH, SavedAntialiasing( OFF.key ) + "vsync = false\n" );
  RecreateRenderSystem();

  ASSERT_TRUE( renderSystem->RestoreDefaults() );
  EXPECT_EQ( renderSystem->GetOptions().Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ true } );
  EXPECT_EQ( renderSystem->SampleCount(), DefaultSamples( renderSystem->GetOptions() ) );
  EXPECT_FALSE( storage.HasFile( CONFIG_PATH ) );
  EXPECT_EQ( storage.FileContents( "config/controls.ini" ), "jump = space\n" );
  EXPECT_EQ( WorldPixel( RenderImage( ROTATED_SQUARE ), 0, 0 ), RED );

  // So the defaults come back after a restart too.
  RecreateRenderSystem();
  EXPECT_EQ( renderSystem->GetOptions().Get( SDLGPURenderSystem2D::VSYNC ), skye::OptionValue{ true } );
  EXPECT_EQ( renderSystem->SampleCount(), DefaultSamples( renderSystem->GetOptions() ) );
  EXPECT_TRUE( renderSystem->TakeConfigMessages().empty() );
}

TEST_P( SDLGPURenderSystem2DTest, WritesNothingUntilAskedTo ) {
  skye::Options & options = renderSystem->GetOptions();
  options.Set( SDLGPURenderSystem2D::VSYNC, false );
  options.Set( SDLGPURenderSystem2D::ANTIALIASING, *AntialiasingChoice( options, OFF.key ) );
  RenderFrame( OpenHidden(), SOME_INSTANCES );
  targets.clear();
  renderSystem.reset();

  EXPECT_EQ( storage.WriteCount(), 0u );
  EXPECT_EQ( storage.FileCount(), 0u );
  EXPECT_EQ( storage.DirectoryCount(), 0u );
}
