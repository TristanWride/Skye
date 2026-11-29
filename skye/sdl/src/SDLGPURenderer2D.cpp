#include "skye/sdl/SDLGPURenderer2D.hpp"

#include "skye/Util.hpp"
#include "skye/sdl/Quad2DShaders.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <tuple>
#include <type_traits>

namespace skye::gfx {

namespace {

// The header names SDL_GPUTextureFormat as uint32_t to avoid including SDL.
static_assert( sizeof( SDL_GPUTextureFormat ) == sizeof( uint32_t ) );

// The quad layout Quad2D.hlsl reads.
static_assert( offsetof( QuadInstance, position ) == 0 );
static_assert( offsetof( QuadInstance, size ) == 8 );
static_assert( offsetof( QuadInstance, colour ) == 16 );
static_assert( offsetof( QuadInstance, rotation ) == 32 );
static_assert( std::is_trivially_copyable_v<QuadInstance> );

// Quad2D.hlsl's View constant buffer.
struct ViewUniforms {
  std::array<float, 2> cameraPosition{};
  std::array<float, 2> scale{};
};

// The fewest quads the buffers are made for, so small scenes do not regrow them frame after frame.
constexpr size_t MIN_QUAD_CAPACITY = 256;

// The most quads one buffer can hold: SDL sizes buffers in 32-bit bytes.
constexpr size_t MAX_QUADS = std::numeric_limits<uint32_t>::max() / sizeof( QuadInstance );

// The vertices Quad2D.hlsl's vertex shader builds per quad: two triangles.
constexpr uint32_t VERTICES_PER_QUAD = 6;

// The format RenderToImage() draws in and returns.
constexpr SDL_GPUTextureFormat IMAGE_FORMAT = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

// Releases a texture of the device it holds.
struct TextureDeleter {
  SDL_GPUDevice * device = nullptr;

  void operator()( SDL_GPUTexture * texture ) const noexcept {
    SDL_ReleaseGPUTexture( device, texture );
  }
};

// Releases a fence of the device it holds.
struct FenceDeleter {
  SDL_GPUDevice * device = nullptr;

  void operator()( SDL_GPUFence * fence ) const noexcept {
    SDL_ReleaseGPUFence( device, fence );
  }
};

}

void SDLGPURenderer2D::DeviceDeleter::operator()( SDL_GPUDevice * device ) const noexcept {
  SDL_DestroyGPUDevice( device );
}

void SDLGPURenderer2D::ShaderDeleter::operator()( SDL_GPUShader * shader ) const noexcept {
  SDL_ReleaseGPUShader( device, shader );
}

void SDLGPURenderer2D::PipelineDeleter::operator()( SDL_GPUGraphicsPipeline * pipeline ) const noexcept {
  SDL_ReleaseGPUGraphicsPipeline( device, pipeline );
}

void SDLGPURenderer2D::BufferDeleter::operator()( SDL_GPUBuffer * buffer ) const noexcept {
  SDL_ReleaseGPUBuffer( device, buffer );
}

void SDLGPURenderer2D::TransferBufferDeleter::operator()( SDL_GPUTransferBuffer * buffer ) const noexcept {
  SDL_ReleaseGPUTransferBuffer( device, buffer );
}

void SDLGPURenderer2D::CommandBufferSubmitter::operator()( SDL_GPUCommandBuffer * commandBuffer ) const noexcept {
  std::ignore = SDL_SubmitGPUCommandBuffer( commandBuffer );
}

SDLGPURenderer2D::SDLGPURenderer2D( window::SDLWindowManager & windows )
  : windows_{ windows } {
#ifdef NDEBUG
  constexpr bool DEBUG_MODE = false;
#else
  // Turns on the driver's validation where it is installed, and SDL's own checks.
  constexpr bool DEBUG_MODE = true;
#endif

  device_ = Device{ SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, DEBUG_MODE, nullptr ) };
  if ( device_ == nullptr )
    util::Fail( "Could not create an SDL_GPU device: {}", SDL_GetError() );

  // SDL picks a driver that takes one of the formats; Vulkan takes SPIR-V and Direct3D 12 takes DXIL.
  const bool                     spirv    = ( SDL_GetGPUShaderFormats( device_.get() ) & SDL_GPU_SHADERFORMAT_SPIRV ) != 0;
  const std::span<const uint8_t> vertex   = spirv ? std::span<const uint8_t>{ shaders::QUAD2D_VERTEX_SPIRV } : std::span<const uint8_t>{ shaders::QUAD2D_VERTEX_DXIL };
  const std::span<const uint8_t> fragment = spirv ? std::span<const uint8_t>{ shaders::QUAD2D_FRAGMENT_SPIRV } : std::span<const uint8_t>{ shaders::QUAD2D_FRAGMENT_DXIL };

  auto info                = SDL_GPUShaderCreateInfo{};
  info.format              = spirv ? SDL_GPU_SHADERFORMAT_SPIRV : SDL_GPU_SHADERFORMAT_DXIL;
  info.code                = vertex.data();
  info.code_size           = vertex.size();
  info.entrypoint          = "VSMain";
  info.stage               = SDL_GPU_SHADERSTAGE_VERTEX;
  info.num_storage_buffers = 1;
  info.num_uniform_buffers = 1;
  vertexShader_            = Shader{ SDL_CreateGPUShader( device_.get(), &info ), ShaderDeleter{ device_.get() } };
  if ( vertexShader_ == nullptr )
    util::Fail( "Could not create the quad vertex shader: {}", SDL_GetError() );

  info.code                = fragment.data();
  info.code_size           = fragment.size();
  info.entrypoint          = "PSMain";
  info.stage               = SDL_GPU_SHADERSTAGE_FRAGMENT;
  info.num_storage_buffers = 0;
  info.num_uniform_buffers = 0;
  fragmentShader_          = Shader{ SDL_CreateGPUShader( device_.get(), &info ), ShaderDeleter{ device_.get() } };
  if ( fragmentShader_ == nullptr )
    util::Fail( "Could not create the quad fragment shader: {}", SDL_GetError() );

  windows_.AddObserver( *this );
}

SDLGPURenderer2D::~SDLGPURenderer2D() {
  commandBuffer_.reset();
  std::ignore = SDL_WaitForGPUIdle( device_.get() );
  for ( const Claim & claim : claims_ )
    SDL_ReleaseWindowFromGPUDevice( device_.get(), claim.native );
  windows_.RemoveObserver( *this );
}

const char * SDLGPURenderer2D::DriverName() const {
  return SDL_GetGPUDeviceDriver( device_.get() );
}

size_t SDLGPURenderer2D::ClaimedWindowCount() const noexcept {
  return claims_.size();
}

void SDLGPURenderer2D::BeginFrame() {
  if ( commandBuffer_ != nullptr ) util::Fail( "BeginFrame() was called during a frame." );

  commandBuffer_ = CommandBuffer{ SDL_AcquireGPUCommandBuffer( device_.get() ) };
  if ( commandBuffer_ == nullptr )
    util::Fail( "Could not acquire a GPU command buffer: {}", SDL_GetError() );
}

void SDLGPURenderer2D::Render( WindowID window, const View2D & view, std::span<const QuadInstance> quads ) {
  if ( commandBuffer_ == nullptr ) util::Fail( "Render() was called outside a frame." );

  Claim * found = ClaimOf( window );
  if ( found == nullptr ) return;

  Claim & claim = *found;
  if ( !claim.acquired ) {
    // Blocks until the window can take a frame, which is what paces the loop to vsync.
    if ( !SDL_WaitAndAcquireGPUSwapchainTexture( commandBuffer_.get(), claim.native, &claim.texture, nullptr, nullptr ) )
      util::Fail( "Could not acquire window {}'s swapchain texture: {}", window, SDL_GetError() );
    claim.acquired = true;
  }

  // SDL gives no texture while the window is minimised or has no area.
  if ( claim.texture == nullptr ) return;

  auto width  = 0;
  auto height = 0;
  if ( !SDL_GetWindowSize( claim.native, &width, &height ) )
    util::Fail( "Could not get window {}'s size: {}", window, SDL_GetError() );
  if ( width <= 0 || height <= 0 ) return;

  if ( !claim.pipeline ) claim.pipeline = PipelineFor( SDL_GetGPUSwapchainTextureFormat( device_.get(), claim.native ) );

  const auto target = Target{ .texture = claim.texture, .pipeline = *claim.pipeline, .size = { static_cast<float>( width ), static_cast<float>( height ) }, .clear = !claim.cleared };
  Draw( commandBuffer_.get(), target, view, quads );
  claim.cleared = true;
}

void SDLGPURenderer2D::EndFrame() {
  if ( commandBuffer_ == nullptr ) util::Fail( "EndFrame() was called outside a frame." );

  for ( Claim & claim : claims_ )
    claim = Claim{ .window = claim.window, .native = claim.native, .pipeline = claim.pipeline };

  if ( !SDL_SubmitGPUCommandBuffer( commandBuffer_.release() ) )
    util::Fail( "Could not submit the frame's GPU commands: {}", SDL_GetError() );
}

std::vector<uint8_t> SDLGPURenderer2D::RenderToImage( std::array<int32_t, 2> size, const View2D & view, std::span<const QuadInstance> quads ) {
  if ( commandBuffer_ != nullptr ) util::Fail( "RenderToImage() was called during a frame." );
  if ( size[0] <= 0 || size[1] <= 0 )
    util::Fail( "Image size ( {}, {} ) must be positive.", size[0], size[1] );

  const auto width     = static_cast<uint32_t>( size[0] );
  const auto height    = static_cast<uint32_t>( size[1] );
  const auto byteCount = static_cast<size_t>( width ) * height * 4;
  if ( byteCount > std::numeric_limits<uint32_t>::max() )
    util::Fail( "Image size ( {}, {} ) is too large.", size[0], size[1] );

  auto textureInfo                 = SDL_GPUTextureCreateInfo{};
  textureInfo.type                 = SDL_GPU_TEXTURETYPE_2D;
  textureInfo.format               = IMAGE_FORMAT;
  textureInfo.usage                = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  textureInfo.width                = width;
  textureInfo.height               = height;
  textureInfo.layer_count_or_depth = 1;
  textureInfo.num_levels           = 1;
  const auto texture               = std::unique_ptr<SDL_GPUTexture, TextureDeleter>{ SDL_CreateGPUTexture( device_.get(), &textureInfo ), TextureDeleter{ device_.get() } };
  if ( texture == nullptr )
    util::Fail( "Could not create an offscreen texture: {}", SDL_GetError() );

  const auto downloadInfo = SDL_GPUTransferBufferCreateInfo{ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = static_cast<uint32_t>( byteCount ), .props = 0 };
  const auto download     = TransferBuffer{ SDL_CreateGPUTransferBuffer( device_.get(), &downloadInfo ), TransferBufferDeleter{ device_.get() } };
  if ( download == nullptr )
    util::Fail( "Could not create a download buffer: {}", SDL_GetError() );

  auto commandBuffer = CommandBuffer{ SDL_AcquireGPUCommandBuffer( device_.get() ) };
  if ( commandBuffer == nullptr )
    util::Fail( "Could not acquire a GPU command buffer: {}", SDL_GetError() );

  const auto target = Target{ .texture = texture.get(), .pipeline = PipelineFor( IMAGE_FORMAT ), .size = { static_cast<float>( width ), static_cast<float>( height ) }, .clear = true };
  Draw( commandBuffer.get(), target, view, quads );

  SDL_GPUCopyPass * copy      = SDL_BeginGPUCopyPass( commandBuffer.get() );
  auto              source    = SDL_GPUTextureRegion{};
  source.texture              = texture.get();
  source.w                    = width;
  source.h                    = height;
  source.d                    = 1;
  auto destination            = SDL_GPUTextureTransferInfo{};
  destination.transfer_buffer = download.get();
  SDL_DownloadFromGPUTexture( copy, &source, &destination );
  SDL_EndGPUCopyPass( copy );

  const auto fence = std::unique_ptr<SDL_GPUFence, FenceDeleter>{ SDL_SubmitGPUCommandBufferAndAcquireFence( commandBuffer.release() ), FenceDeleter{ device_.get() } };
  if ( fence == nullptr )
    util::Fail( "Could not submit the offscreen render: {}", SDL_GetError() );

  SDL_GPUFence * fences[] = { fence.get() };
  if ( !SDL_WaitForGPUFences( device_.get(), true, fences, 1 ) )
    util::Fail( "Could not wait for the offscreen render: {}", SDL_GetError() );

  const void * mapped = SDL_MapGPUTransferBuffer( device_.get(), download.get(), false );
  if ( mapped == nullptr )
    util::Fail( "Could not map the download buffer: {}", SDL_GetError() );

  auto pixels = std::vector<uint8_t>( byteCount );
  std::memcpy( pixels.data(), mapped, byteCount );
  SDL_UnmapGPUTransferBuffer( device_.get(), download.get() );
  return pixels;
}

void SDLGPURenderer2D::OnWindowClosing( WindowID window, SDL_Window * native ) {
  const auto found = std::ranges::find( claims_, window, &Claim::window );
  if ( found == claims_.end() ) return;

  // Its swapchain texture would be presented after SDL destroyed the window.
  if ( found->acquired )
    util::Fail( "Window {} was closed during a frame that rendered it.", window );

  SDL_ReleaseWindowFromGPUDevice( device_.get(), native );
  claims_.erase( found );
}

SDLGPURenderer2D::Claim * SDLGPURenderer2D::ClaimOf( WindowID window ) {
  SDL_Window * native = windows_.NativeWindow( window );

  const auto found = std::ranges::find( claims_, window, &Claim::window );
  if ( found != claims_.end() ) return &*found;

  // SDL 3.4's Vulkan driver reports success for a window it cannot make a swapchain for yet (minimised or with no
  // area) without recording the claim, so such windows wait to be claimed until they can be drawn.
  auto width  = 0;
  auto height = 0;
  if ( !SDL_GetWindowSizeInPixels( native, &width, &height ) )
    util::Fail( "Could not get window {}'s size: {}", window, SDL_GetError() );
  if ( ( SDL_GetWindowFlags( native ) & SDL_WINDOW_MINIMIZED ) != 0 || width <= 0 || height <= 0 ) return nullptr;

  if ( !SDL_ClaimWindowForGPUDevice( device_.get(), native ) )
    util::Fail( "Could not claim window {} for the GPU: {}", window, SDL_GetError() );

  return &claims_.emplace_back( Claim{ .window = window, .native = native } );
}

size_t SDLGPURenderer2D::PipelineFor( uint32_t format ) {
  const auto found = std::ranges::find( pipelines_, format, &FormatPipeline::format );
  if ( found != pipelines_.end() ) return static_cast<size_t>( found - pipelines_.begin() );

  // Straight alpha: colour = src * srcAlpha + dst * ( 1 - srcAlpha ), alpha = srcAlpha + dstAlpha * ( 1 - srcAlpha ).
  auto colourTarget                              = SDL_GPUColorTargetDescription{};
  colourTarget.format                            = static_cast<SDL_GPUTextureFormat>( format );
  colourTarget.blend_state.enable_blend          = true;
  colourTarget.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
  colourTarget.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  colourTarget.blend_state.color_blend_op        = SDL_GPU_BLENDOP_ADD;
  colourTarget.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
  colourTarget.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  colourTarget.blend_state.alpha_blend_op        = SDL_GPU_BLENDOP_ADD;

  // No vertex input: the vertex shader builds every vertex from the storage buffer.
  auto info                                  = SDL_GPUGraphicsPipelineCreateInfo{};
  info.vertex_shader                         = vertexShader_.get();
  info.fragment_shader                       = fragmentShader_.get();
  info.primitive_type                        = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode            = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode            = SDL_GPU_CULLMODE_NONE; // Negative sizes mirror a quad, flipping its winding.
  info.target_info.color_target_descriptions = &colourTarget;
  info.target_info.num_color_targets         = 1;

  auto pipeline = Pipeline{ SDL_CreateGPUGraphicsPipeline( device_.get(), &info ), PipelineDeleter{ device_.get() } };
  if ( pipeline == nullptr )
    util::Fail( "Could not create the quad pipeline: {}", SDL_GetError() );

  pipelines_.push_back( FormatPipeline{ .format = format, .pipeline = std::move( pipeline ) } );
  return pipelines_.size() - 1;
}

void SDLGPURenderer2D::Reserve( size_t count ) {
  if ( count <= quadCapacity_ ) return;
  if ( count > MAX_QUADS )
    util::Fail( "{} quads are more than the {} one draw can take.", count, MAX_QUADS );

  // Doubling keeps regrowth rare as a scene grows. SDL keeps the old buffers alive while earlier commands use them.
  const size_t capacity = std::min( std::bit_ceil( std::max( count, MIN_QUAD_CAPACITY ) ), MAX_QUADS );
  const auto   bytes    = static_cast<uint32_t>( capacity * sizeof( QuadInstance ) );

  const auto bufferInfo = SDL_GPUBufferCreateInfo{ .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = bytes, .props = 0 };
  auto       buffer     = Buffer{ SDL_CreateGPUBuffer( device_.get(), &bufferInfo ), BufferDeleter{ device_.get() } };
  if ( buffer == nullptr )
    util::Fail( "Could not create the quad buffer: {}", SDL_GetError() );

  const auto uploadInfo = SDL_GPUTransferBufferCreateInfo{ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes, .props = 0 };
  auto       upload     = TransferBuffer{ SDL_CreateGPUTransferBuffer( device_.get(), &uploadInfo ), TransferBufferDeleter{ device_.get() } };
  if ( upload == nullptr )
    util::Fail( "Could not create the quad upload buffer: {}", SDL_GetError() );

  quadBuffer_   = std::move( buffer );
  uploadBuffer_ = std::move( upload );
  quadCapacity_ = capacity;
}

void SDLGPURenderer2D::Draw( SDL_GPUCommandBuffer * commandBuffer, const Target & target, const View2D & view, std::span<const QuadInstance> quads ) {
  if ( !quads.empty() ) {
    Reserve( quads.size() );
    const auto bytes = static_cast<uint32_t>( quads.size_bytes() );

    // Cycling gives a fresh copy of each buffer if an earlier Render() this frame still uses it.
    void * mapped = SDL_MapGPUTransferBuffer( device_.get(), uploadBuffer_.get(), true );
    if ( mapped == nullptr )
      util::Fail( "Could not map the quad upload buffer: {}", SDL_GetError() );
    std::memcpy( mapped, quads.data(), bytes );
    SDL_UnmapGPUTransferBuffer( device_.get(), uploadBuffer_.get() );

    SDL_GPUCopyPass * copy        = SDL_BeginGPUCopyPass( commandBuffer );
    const auto        source      = SDL_GPUTransferBufferLocation{ .transfer_buffer = uploadBuffer_.get(), .offset = 0 };
    const auto        destination = SDL_GPUBufferRegion{ .buffer = quadBuffer_.get(), .offset = 0, .size = bytes };
    SDL_UploadToGPUBuffer( copy, &source, &destination, true );
    SDL_EndGPUCopyPass( copy );
  }

  auto colourTarget        = SDL_GPUColorTargetInfo{};
  colourTarget.texture     = target.texture;
  colourTarget.clear_color = SDL_FColor{ view.clearColour[0], view.clearColour[1], view.clearColour[2], view.clearColour[3] };
  colourTarget.load_op     = target.clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
  colourTarget.store_op    = SDL_GPU_STOREOP_STORE;

  SDL_GPURenderPass * pass = SDL_BeginGPURenderPass( commandBuffer, &colourTarget, 1, nullptr );
  if ( pass == nullptr )
    util::Fail( "Could not begin a render pass: {}", SDL_GetError() );

  if ( !quads.empty() ) {
    // 2 * zoom / size maps target coordinates (zoom per world unit) onto normalised device coordinates' span of 2.
    const auto uniforms = ViewUniforms{
      .cameraPosition = view.position,
      .scale          = { 2 * view.zoom / target.size[0], 2 * view.zoom / target.size[1] },
    };
    SDL_GPUBuffer * buffers[] = { quadBuffer_.get() };
    SDL_BindGPUGraphicsPipeline( pass, pipelines_[target.pipeline].pipeline.get() );
    SDL_BindGPUVertexStorageBuffers( pass, 0, buffers, 1 );
    SDL_PushGPUVertexUniformData( commandBuffer, 0, &uniforms, sizeof( uniforms ) );
    SDL_DrawGPUPrimitives( pass, VERTICES_PER_QUAD, static_cast<uint32_t>( quads.size() ), 0, 0 );
  }

  SDL_EndGPURenderPass( pass );
}

}
