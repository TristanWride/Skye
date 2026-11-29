#include "skye/sdl/SDLGPURenderer2D.hpp"

#include "skye/Util.hpp"
#include "skye/sdl/Mesh2DShaders.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <limits>
#include <span>
#include <tuple>
#include <type_traits>

namespace skye::gfx {

namespace {

// The header names SDL_GPUTextureFormat and SDL_GPUBufferUsageFlags as uint32_t to avoid including SDL.
static_assert( sizeof( SDL_GPUTextureFormat ) == sizeof( uint32_t ) );
static_assert( std::is_same_v<SDL_GPUBufferUsageFlags, uint32_t> );

// The instance layout Mesh2D.hlsl's instance-rate vertex attributes read. The mesh ID at the end is skipped.
static_assert( offsetof( MeshInstance, position ) == 0 );
static_assert( offsetof( MeshInstance, scale ) == 8 );
static_assert( offsetof( MeshInstance, colour ) == 16 );
static_assert( offsetof( MeshInstance, rotation ) == 32 );
static_assert( std::is_trivially_copyable_v<MeshInstance> );

// Mesh2D.hlsl's View constant buffer.
struct ViewUniforms {
  std::array<float, 2> cameraPosition{};
  std::array<float, 2> ndcPerUnit{};
};

// The vertex buffer slots Mesh2D.hlsl's attributes read from. Later vertex streams (such as texture coordinates) get
// slots of their own.
constexpr uint32_t POSITION_SLOT = 0;
constexpr uint32_t INSTANCE_SLOT = 1;

// The fewest elements a buffer is made for, so small scenes do not regrow them frame after frame.
constexpr size_t MIN_CAPACITY = 256;

// SDL sizes buffers in 32-bit bytes.
constexpr size_t MAX_BUFFER_BYTES = std::numeric_limits<uint32_t>::max();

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

// Returns whether the instance is mirrored: an odd number of negative scale components reverses its winding.
[[nodiscard]] bool IsMirrored( const MeshInstance & instance ) noexcept {
  return ( instance.scale[0] < 0 ) != ( instance.scale[1] < 0 );
}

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
  // The draw commands are uploaded byte for byte as SDL's.
  static_assert( sizeof( DrawCommand ) == sizeof( SDL_GPUIndexedIndirectDrawCommand ) );
  static_assert( offsetof( DrawCommand, indexCount ) == offsetof( SDL_GPUIndexedIndirectDrawCommand, num_indices ) );
  static_assert( offsetof( DrawCommand, instanceCount ) == offsetof( SDL_GPUIndexedIndirectDrawCommand, num_instances ) );
  static_assert( offsetof( DrawCommand, firstIndex ) == offsetof( SDL_GPUIndexedIndirectDrawCommand, first_index ) );
  static_assert( offsetof( DrawCommand, vertexOffset ) == offsetof( SDL_GPUIndexedIndirectDrawCommand, vertex_offset ) );
  static_assert( offsetof( DrawCommand, firstInstance ) == offsetof( SDL_GPUIndexedIndirectDrawCommand, first_instance ) );

#ifdef NDEBUG
  constexpr bool DEBUG_MODE = false;
#else
  // Turns on the driver's validation where it is installed, and SDL's own checks.
  constexpr bool DEBUG_MODE = true;
#endif

  // SDL's Vulkan driver requires drawIndirectFirstInstance by default (SDL_gpu.h's
  // SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN), which the draw commands' first instances
  // rely on; Direct3D 12 always supports it.
  device_ = Device{ SDL_CreateGPUDevice( SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, DEBUG_MODE, nullptr ) };
  if ( device_ == nullptr )
    util::Fail( "Could not create an SDL_GPU device: {}", SDL_GetError() );

  // SDL picks a driver that takes one of the formats; Vulkan takes SPIR-V and Direct3D 12 takes DXIL.
  const bool                     spirv    = ( SDL_GetGPUShaderFormats( device_.get() ) & SDL_GPU_SHADERFORMAT_SPIRV ) != 0;
  const std::span<const uint8_t> vertex   = spirv ? std::span<const uint8_t>{ shaders::MESH2D_VERTEX_SPIRV } : std::span<const uint8_t>{ shaders::MESH2D_VERTEX_DXIL };
  const std::span<const uint8_t> fragment = spirv ? std::span<const uint8_t>{ shaders::MESH2D_FRAGMENT_SPIRV } : std::span<const uint8_t>{ shaders::MESH2D_FRAGMENT_DXIL };

  auto info                = SDL_GPUShaderCreateInfo{};
  info.format              = spirv ? SDL_GPU_SHADERFORMAT_SPIRV : SDL_GPU_SHADERFORMAT_DXIL;
  info.code                = vertex.data();
  info.code_size           = vertex.size();
  info.entrypoint          = "VSMain";
  info.stage               = SDL_GPU_SHADERSTAGE_VERTEX;
  info.num_uniform_buffers = 1;
  vertexShader_            = Shader{ SDL_CreateGPUShader( device_.get(), &info ), ShaderDeleter{ device_.get() } };
  if ( vertexShader_ == nullptr )
    util::Fail( "Could not create the mesh vertex shader: {}", SDL_GetError() );

  info.code                = fragment.data();
  info.code_size           = fragment.size();
  info.entrypoint          = "PSMain";
  info.stage               = SDL_GPU_SHADERSTAGE_FRAGMENT;
  info.num_uniform_buffers = 0;
  fragmentShader_          = Shader{ SDL_CreateGPUShader( device_.get(), &info ), ShaderDeleter{ device_.get() } };
  if ( fragmentShader_ == nullptr )
    util::Fail( "Could not create the mesh fragment shader: {}", SDL_GetError() );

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

size_t SDLGPURenderer2D::StoredVertexCount() const noexcept {
  return positions_.data.size();
}

void SDLGPURenderer2D::CreateMesh( MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  if ( mesh == 0 ) util::Fail( "Mesh ID 0 is never valid." );
  ValidateMeshGeometry( positions, indices );

  const size_t index = MeshIDAllocator::IndexOf( mesh );
  if ( index < meshes_.size() && meshes_[index].id != 0 )
    util::Fail( "Mesh {}'s slot is taken by mesh {}.", mesh, meshes_[index].id );

  // Every stream must stay addressable in one SDL buffer, which also keeps vertex offsets within int32_t.
  if ( ( positions_.data.size() + positions.size() ) * sizeof( positions[0] ) > MAX_BUFFER_BYTES )
    util::Fail( "Mesh {}'s {} vertices do not fit beside the {} stored.", mesh, positions.size(), positions_.data.size() );
  if ( ( indices_.data.size() + indices.size() ) * sizeof( indices[0] ) > MAX_BUFFER_BYTES )
    util::Fail( "Mesh {}'s {} indices do not fit beside the {} stored.", mesh, indices.size(), indices_.data.size() );

  if ( index >= meshes_.size() ) meshes_.resize( index + 1 );
  meshes_[index] = MeshRange{
    .id          = mesh,
    .firstVertex = static_cast<uint32_t>( positions_.data.size() ),
    .vertexCount = static_cast<uint32_t>( positions.size() ),
    .firstIndex  = static_cast<uint32_t>( indices_.data.size() ),
    .indexCount  = static_cast<uint32_t>( indices.size() ),
  };
  positions_.data.insert( positions_.data.end(), positions.begin(), positions.end() );
  indices_.data.insert( indices_.data.end(), indices.begin(), indices.end() );
}

void SDLGPURenderer2D::DestroyMesh( MeshID mesh ) {
  const MeshRange & range = RangeOf( mesh );
  deadVertices_ += range.vertexCount;
  deadIndices_ += range.indexCount;
  meshes_[MeshIDAllocator::IndexOf( mesh )] = MeshRange{};

  // Compacting only once the holes outweigh the live geometry keeps its cost amortised over the destroys that made them.
  if ( deadVertices_ * 2 > positions_.data.size() || deadIndices_ * 2 > indices_.data.size() ) Compact();
}

void SDLGPURenderer2D::BeginFrame() {
  if ( commandBuffer_ != nullptr ) util::Fail( "BeginFrame() was called during a frame." );

  commandBuffer_ = CommandBuffer{ SDL_AcquireGPUCommandBuffer( device_.get() ) };
  if ( commandBuffer_ == nullptr )
    util::Fail( "Could not acquire a GPU command buffer: {}", SDL_GetError() );
}

void SDLGPURenderer2D::Render( WindowID window, const View2D & view, std::span<const MeshInstance> instances ) {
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
  Draw( commandBuffer_.get(), target, view, instances );
  claim.cleared = true;
}

void SDLGPURenderer2D::EndFrame() {
  if ( commandBuffer_ == nullptr ) util::Fail( "EndFrame() was called outside a frame." );

  for ( Claim & claim : claims_ )
    claim = Claim{ .window = claim.window, .native = claim.native, .pipeline = claim.pipeline };

  if ( !SDL_SubmitGPUCommandBuffer( commandBuffer_.release() ) )
    util::Fail( "Could not submit the frame's GPU commands: {}", SDL_GetError() );
}

std::vector<uint8_t> SDLGPURenderer2D::RenderToImage( std::array<int32_t, 2> size, const View2D & view, std::span<const MeshInstance> instances ) {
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
  Draw( commandBuffer.get(), target, view, instances );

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

size_t SDLGPURenderer2D::LastDrawCount() const noexcept {
  return batches_.size();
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

  // Positions come per vertex from the shared stream; everything else per instance, read straight from MeshInstance.
  const SDL_GPUVertexBufferDescription buffers[] = {
    { .slot = POSITION_SLOT, .pitch = sizeof( std::array<float, 2> ), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX, .instance_step_rate = 0 },
    { .slot = INSTANCE_SLOT, .pitch = sizeof( MeshInstance ), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE, .instance_step_rate = 0 },
  };
  const SDL_GPUVertexAttribute attributes[] = {
    { .location = 0, .buffer_slot = POSITION_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = 0 },
    { .location = 1, .buffer_slot = INSTANCE_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof( MeshInstance, position ) },
    { .location = 2, .buffer_slot = INSTANCE_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof( MeshInstance, scale ) },
    { .location = 3, .buffer_slot = INSTANCE_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof( MeshInstance, colour ) },
    { .location = 4, .buffer_slot = INSTANCE_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, .offset = offsetof( MeshInstance, rotation ) },
  };

  auto info                                          = SDL_GPUGraphicsPipelineCreateInfo{};
  info.vertex_shader                                 = vertexShader_.get();
  info.fragment_shader                               = fragmentShader_.get();
  info.vertex_input_state.vertex_buffer_descriptions = buffers;
  info.vertex_input_state.num_vertex_buffers         = static_cast<uint32_t>( std::size( buffers ) );
  info.vertex_input_state.vertex_attributes          = attributes;
  info.vertex_input_state.num_vertex_attributes      = static_cast<uint32_t>( std::size( attributes ) );
  info.primitive_type                                = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode                    = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode                    = SDL_GPU_CULLMODE_BACK;
  info.target_info.color_target_descriptions         = &colourTarget;
  info.target_info.num_color_targets                 = 1;

  // SDL_GPU's clip space is y-up on every driver (its Vulkan driver flips the viewport), and the view transform only
  // scales and moves, so a triangle counter-clockwise in world space is counter-clockwise on screen too.
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  auto unmirrored                  = Pipeline{ SDL_CreateGPUGraphicsPipeline( device_.get(), &info ), PipelineDeleter{ device_.get() } };
  if ( unmirrored == nullptr )
    util::Fail( "Could not create the mesh pipeline: {}", SDL_GetError() );

  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_CLOCKWISE;
  auto mirrored                    = Pipeline{ SDL_CreateGPUGraphicsPipeline( device_.get(), &info ), PipelineDeleter{ device_.get() } };
  if ( mirrored == nullptr )
    util::Fail( "Could not create the mirrored mesh pipeline: {}", SDL_GetError() );

  pipelines_.push_back( FormatPipeline{ .format = format, .unmirrored = std::move( unmirrored ), .mirrored = std::move( mirrored ) } );
  return pipelines_.size() - 1;
}

const SDLGPURenderer2D::MeshRange & SDLGPURenderer2D::RangeOf( MeshID mesh ) const {
  const size_t index = MeshIDAllocator::IndexOf( mesh );
  if ( mesh == 0 || index >= meshes_.size() || meshes_[index].id != mesh )
    util::Fail( "Mesh {} does not exist.", mesh );

  return meshes_[index];
}

void SDLGPURenderer2D::Compact() {
  auto positions = std::vector<std::array<float, 2>>{};
  auto indices   = std::vector<uint32_t>{};
  positions.reserve( positions_.data.size() - deadVertices_ );
  indices.reserve( indices_.data.size() - deadIndices_ );

  for ( MeshRange & range : meshes_ ) {
    if ( range.id == 0 ) continue;

    const auto firstPosition = positions_.data.begin() + range.firstVertex;
    const auto firstIndex    = indices_.data.begin() + range.firstIndex;
    range.firstVertex        = static_cast<uint32_t>( positions.size() );
    range.firstIndex         = static_cast<uint32_t>( indices.size() );
    positions.insert( positions.end(), firstPosition, firstPosition + range.vertexCount );
    indices.insert( indices.end(), firstIndex, firstIndex + range.indexCount );
  }

  // Indices are relative to their mesh's first vertex (the draw's vertex offset), so they move unchanged.
  positions_.data     = std::move( positions );
  indices_.data       = std::move( indices );
  positions_.uploaded = 0;
  indices_.uploaded   = 0;
  deadVertices_       = 0;
  deadIndices_        = 0;
}

void SDLGPURenderer2D::BuildCommands( std::span<const MeshInstance> instances ) {
  commands_.clear();
  batches_.clear();

  for ( size_t i = 0; i < instances.size(); ++i ) {
    const MeshInstance & instance = instances[i];
    const bool           mirrored = IsMirrored( instance );
    if ( i > 0 && instance.mesh == instances[i - 1].mesh && mirrored == IsMirrored( instances[i - 1] ) ) {
      ++commands_.back().instanceCount;
      continue;
    }

    const MeshRange & range = RangeOf( instance.mesh );
    commands_.push_back( DrawCommand{
      .indexCount    = range.indexCount,
      .instanceCount = 1,
      .firstIndex    = range.firstIndex,
      .vertexOffset  = static_cast<int32_t>( range.firstVertex ),
      .firstInstance = static_cast<uint32_t>( i ),
    } );

    // Each change of mirroring needs the other pipeline, so the commands so far are one draw and the next start another.
    if ( batches_.empty() || batches_.back().mirrored != mirrored )
      batches_.push_back( DrawBatch{ .firstCommand = static_cast<uint32_t>( commands_.size() - 1 ), .commandCount = 0, .mirrored = mirrored } );
    ++batches_.back().commandCount;
  }
}

bool SDLGPURenderer2D::Reserve( Buffer & buffer, size_t & capacity, size_t count, size_t elementSize, uint32_t usage ) {
  if ( count <= capacity ) return false;
  if ( count > MAX_BUFFER_BYTES / elementSize )
    util::Fail( "{} elements of {} bytes are more than one GPU buffer can hold.", count, elementSize );

  // Doubling keeps regrowth rare as a scene grows. SDL keeps the old buffer alive while earlier commands use it.
  const size_t newCapacity = std::min( std::bit_ceil( std::max( count, MIN_CAPACITY ) ), MAX_BUFFER_BYTES / elementSize );
  const auto   info        = SDL_GPUBufferCreateInfo{ .usage = usage, .size = static_cast<uint32_t>( newCapacity * elementSize ), .props = 0 };
  auto         created     = Buffer{ SDL_CreateGPUBuffer( device_.get(), &info ), BufferDeleter{ device_.get() } };
  if ( created == nullptr )
    util::Fail( "Could not create a GPU buffer of {} bytes: {}", info.size, SDL_GetError() );

  buffer   = std::move( created );
  capacity = newCapacity;
  return true;
}

void SDLGPURenderer2D::ReserveUpload( size_t bytes ) {
  if ( bytes <= uploadCapacity_ ) return;
  if ( bytes > MAX_BUFFER_BYTES )
    util::Fail( "{} bytes are more than one upload can take.", bytes );

  const size_t capacity = std::min( std::bit_ceil( std::max( bytes, MIN_CAPACITY * sizeof( MeshInstance ) ) ), MAX_BUFFER_BYTES );
  const auto   info     = SDL_GPUTransferBufferCreateInfo{ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = static_cast<uint32_t>( capacity ), .props = 0 };
  auto         upload   = TransferBuffer{ SDL_CreateGPUTransferBuffer( device_.get(), &info ), TransferBufferDeleter{ device_.get() } };
  if ( upload == nullptr )
    util::Fail( "Could not create an upload buffer of {} bytes: {}", capacity, SDL_GetError() );

  uploadBuffer_   = std::move( upload );
  uploadCapacity_ = capacity;
}

void SDLGPURenderer2D::Draw( SDL_GPUCommandBuffer * commandBuffer, const Target & target, const View2D & view, std::span<const MeshInstance> instances ) {
  BuildCommands( instances );

  if ( !instances.empty() ) {
    // A replaced geometry buffer starts empty, so its whole stream is uploaded again.
    if ( Reserve( positions_.buffer, positions_.capacity, positions_.data.size(), sizeof( positions_.data[0] ), SDL_GPU_BUFFERUSAGE_VERTEX ) ) positions_.uploaded = 0;
    if ( Reserve( indices_.buffer, indices_.capacity, indices_.data.size(), sizeof( indices_.data[0] ), SDL_GPU_BUFFERUSAGE_INDEX ) ) indices_.uploaded = 0;
    std::ignore = Reserve( instanceBuffer_, instanceCapacity_, instances.size(), sizeof( MeshInstance ), SDL_GPU_BUFFERUSAGE_VERTEX );
    std::ignore = Reserve( indirectBuffer_, indirectCapacity_, commands_.size(), sizeof( DrawCommand ), SDL_GPU_BUFFERUSAGE_INDIRECT );

    // One transfer buffer carries, in order: new positions, new indices, the instances and the draw commands. Every
    // element size is a multiple of 4 bytes, so each part stays aligned.
    const std::span<const std::array<float, 2>> newPositions  = std::span{ positions_.data }.subspan( positions_.uploaded );
    const std::span<const uint32_t>             newIndices    = std::span{ indices_.data }.subspan( indices_.uploaded );
    const std::span<const DrawCommand>          commands      = commands_;
    const size_t                                indexStart    = newPositions.size_bytes();
    const size_t                                instanceStart = indexStart + newIndices.size_bytes();
    const size_t                                commandStart  = instanceStart + instances.size_bytes();
    const size_t                                bytes         = commandStart + commands.size_bytes();
    ReserveUpload( bytes );

    // Cycling gives a fresh transfer buffer if an earlier upload still uses it.
    auto * mapped = static_cast<std::byte *>( SDL_MapGPUTransferBuffer( device_.get(), uploadBuffer_.get(), true ) );
    if ( mapped == nullptr )
      util::Fail( "Could not map the upload buffer: {}", SDL_GetError() );
    std::memcpy( mapped, newPositions.data(), newPositions.size_bytes() );
    std::memcpy( mapped + indexStart, newIndices.data(), newIndices.size_bytes() );
    std::memcpy( mapped + instanceStart, instances.data(), instances.size_bytes() );
    std::memcpy( mapped + commandStart, commands.data(), commands.size_bytes() );
    SDL_UnmapGPUTransferBuffer( device_.get(), uploadBuffer_.get() );

    // Records an upload from the transfer buffer. A whole-buffer upload cycles, so draws recorded earlier keep the old
    // contents; appending must not, as it keeps the contents already there, which nothing recorded earlier reads.
    SDL_GPUCopyPass * copy   = SDL_BeginGPUCopyPass( commandBuffer );
    const auto        upload = [&]( size_t from, SDL_GPUBuffer * buffer, size_t offset, size_t size, bool cycle ) {
      if ( size == 0 ) return;
      const auto source      = SDL_GPUTransferBufferLocation{ .transfer_buffer = uploadBuffer_.get(), .offset = static_cast<uint32_t>( from ) };
      const auto destination = SDL_GPUBufferRegion{ .buffer = buffer, .offset = static_cast<uint32_t>( offset ), .size = static_cast<uint32_t>( size ) };
      SDL_UploadToGPUBuffer( copy, &source, &destination, cycle );
    };
    upload( 0, positions_.buffer.get(), positions_.uploaded * sizeof( positions_.data[0] ), newPositions.size_bytes(), positions_.uploaded == 0 );
    upload( indexStart, indices_.buffer.get(), indices_.uploaded * sizeof( indices_.data[0] ), newIndices.size_bytes(), indices_.uploaded == 0 );
    upload( instanceStart, instanceBuffer_.get(), 0, instances.size_bytes(), true );
    upload( commandStart, indirectBuffer_.get(), 0, commands.size_bytes(), true );
    SDL_EndGPUCopyPass( copy );

    positions_.uploaded = positions_.data.size();
    indices_.uploaded   = indices_.data.size();
  }

  auto colourTarget        = SDL_GPUColorTargetInfo{};
  colourTarget.texture     = target.texture;
  colourTarget.clear_color = SDL_FColor{ view.clearColour[0], view.clearColour[1], view.clearColour[2], view.clearColour[3] };
  colourTarget.load_op     = target.clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
  colourTarget.store_op    = SDL_GPU_STOREOP_STORE;

  SDL_GPURenderPass * pass = SDL_BeginGPURenderPass( commandBuffer, &colourTarget, 1, nullptr );
  if ( pass == nullptr )
    util::Fail( "Could not begin a render pass: {}", SDL_GetError() );

  if ( !batches_.empty() ) {
    // 2 * zoom / size maps target coordinates (zoom per world unit) onto normalised device coordinates' span of 2.
    const auto uniforms = ViewUniforms{
      .cameraPosition = view.position,
      .ndcPerUnit     = { 2 * view.zoom / target.size[0], 2 * view.zoom / target.size[1] },
    };
    const SDL_GPUBufferBinding vertexBuffers[] = {
      { .buffer = positions_.buffer.get(), .offset = 0 },
      { .buffer = instanceBuffer_.get(), .offset = 0 },
    };
    const auto             indexBuffer = SDL_GPUBufferBinding{ .buffer = indices_.buffer.get(), .offset = 0 };
    const FormatPipeline & pipelines   = pipelines_[target.pipeline];

    for ( const DrawBatch & batch : batches_ ) {
      SDL_BindGPUGraphicsPipeline( pass, batch.mirrored ? pipelines.mirrored.get() : pipelines.unmirrored.get() );
      SDL_BindGPUVertexBuffers( pass, POSITION_SLOT, vertexBuffers, static_cast<uint32_t>( std::size( vertexBuffers ) ) );
      SDL_BindGPUIndexBuffer( pass, &indexBuffer, SDL_GPU_INDEXELEMENTSIZE_32BIT );
      SDL_PushGPUVertexUniformData( commandBuffer, 0, &uniforms, sizeof( uniforms ) );
      SDL_DrawGPUIndexedPrimitivesIndirect( pass, indirectBuffer_.get(), static_cast<uint32_t>( batch.firstCommand * sizeof( DrawCommand ) ), batch.commandCount );
    }
  }

  SDL_EndGPURenderPass( pass );
}

}
