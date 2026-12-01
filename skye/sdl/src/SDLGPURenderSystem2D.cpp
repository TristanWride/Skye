#include "skye/sdl/SDLGPURenderSystem2D.hpp"

#include "skye/OptionsConfig.hpp"
#include "skye/Util.hpp"
#include "skye/sdl/Mesh2DShaders.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace skye::sdl {

namespace {

// The header names SDL_GPUTextureFormat and SDL_GPUBufferUsageFlags as uint32_t to avoid including SDL.
static_assert( sizeof( SDL_GPUTextureFormat ) == sizeof( uint32_t ) );
static_assert( std::is_same_v<SDL_GPUBufferUsageFlags, uint32_t> );

/// The instance layout Mesh2D.hlsl's instance-rate vertex attributes read: a MeshInstance with the instance's depth in
/// place of its mesh ID, which the GPU has no use for.
struct GPUInstance {
  std::array<float, 2> position{};
  std::array<float, 2> scale{};
  std::array<float, 4> colour{};
  float                rotation{ 0 };
  float                depth{ 0 };
};

static_assert( sizeof( GPUInstance ) == sizeof( gfx::MeshInstance ) && std::is_trivially_copyable_v<GPUInstance> );

/// Mesh2D.hlsl's View constant buffer.
struct ViewUniforms {
  std::array<float, 2> cameraPosition{};
  std::array<float, 2> ndcPerUnit{};
};

/// The vertex buffer slots Mesh2D.hlsl's attributes read from. Later vertex streams (such as texture coordinates) get
/// slots of their own.
constexpr uint32_t POSITION_SLOT = 0;
constexpr uint32_t INSTANCE_SLOT = 1;

/// The fewest elements a buffer is made for, so small scenes do not regrow them frame after frame.
constexpr size_t MIN_CAPACITY = 256;

/// SDL sizes buffers in 32-bit bytes.
constexpr size_t MAX_BUFFER_BYTES = std::numeric_limits<uint32_t>::max();

/// The format RenderToImage() draws in and returns.
constexpr SDL_GPUTextureFormat IMAGE_FORMAT = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

/// The format SDL gives SDR swapchains on Direct3D 12 and, usually, Vulkan; checked with IMAGE_FORMAT when picking the
/// sample count, so windows can be drawn at the count RenderToImage() is.
constexpr SDL_GPUTextureFormat SWAPCHAIN_FORMAT = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;

/// The depth buffer is cleared to this, behind every instance.
constexpr float CLEAR_DEPTH = 1;

/// The step between consecutive instances' depths, 2^-DEPTH_BITS: the spacing of floats in [0.5, 1), so every depth
/// down to 0.5 is exact. In D24_UNORM, depth d is stored as d * ( 2^DEPTH_BITS - 1 ) rounded, which keeps each of these
/// depths 1 apart while ( index + 1 ) * DEPTH_STEP stays below 0.5 (MAX_INSTANCES_PER_RENDER).
constexpr float DEPTH_STEP = 1.0f / static_cast<float>( uint64_t{ 1 } << SDLGPURenderSystem2D::DEPTH_BITS );

/// Textures are 2D, with one layer (or depth slice) and one mip level, and one colour target is drawn into at a time.
constexpr uint32_t TEXTURE_LAYERS      = 1;
constexpr uint32_t TEXTURE_LEVELS      = 1;
constexpr uint32_t COLOUR_TARGET_COUNT = 1;

using AntialiasingChoice = SDLGPURenderSystem2D::AntialiasingChoice;

/// SDL's name for each sample count an ANTIALIASING choice has.
struct SampleCountName {
  uint32_t           samples{ 1 };
  SDL_GPUSampleCount sdlCount{ SDL_GPU_SAMPLECOUNT_1 };
};

constexpr auto SAMPLE_COUNT_NAMES = std::array{
  SampleCountName{ .samples = 1, .sdlCount = SDL_GPU_SAMPLECOUNT_1 },
  SampleCountName{ .samples = 2, .sdlCount = SDL_GPU_SAMPLECOUNT_2 },
  SampleCountName{ .samples = 4, .sdlCount = SDL_GPU_SAMPLECOUNT_4 },
  SampleCountName{ .samples = 8, .sdlCount = SDL_GPU_SAMPLECOUNT_8 },
};

/// ANTIALIASING's default samples per pixel, or the most below it the GPU can do.
constexpr uint32_t DEFAULT_SAMPLES = 4;

/// The entry points of Mesh2D.hlsl's shaders, and how many uniform buffers each reads.
constexpr const char * VERTEX_ENTRY_POINT       = "VSMain";
constexpr const char * FRAGMENT_ENTRY_POINT     = "PSMain";
constexpr uint32_t     VERTEX_UNIFORM_BUFFERS   = 1;
constexpr uint32_t     FRAGMENT_UNIFORM_BUFFERS = 0;

/// The slot the view's uniform buffer is pushed into: the first of the VERTEX_UNIFORM_BUFFERS the vertex shader reads.
constexpr uint32_t VIEW_UNIFORM_SLOT = 0;

/// The vertex attribute locations of Mesh2D.hlsl's inputs: the LOCATION( n ) of its VertexInput fields, which are also
/// their TEXCOORDn semantics, so each must match the shader.
constexpr uint32_t POSITION_LOCATION          = 0;
constexpr uint32_t INSTANCE_POSITION_LOCATION = 1;
constexpr uint32_t SCALE_LOCATION             = 2;
constexpr uint32_t COLOUR_LOCATION            = 3;
constexpr uint32_t ROTATION_LOCATION          = 4;
constexpr uint32_t DEPTH_LOCATION             = 5;

/// Where a pipeline sits among a format's, as PipelineIndex() adds up: translucent ones follow the opaque ones, and a
/// mirrored one follows its unmirrored one.
constexpr size_t TRANSLUCENT_PIPELINE_OFFSET = 2;
constexpr size_t MIRRORED_PIPELINE_OFFSET    = 1;

/// Instances are drawn in buckets by mesh, unmirrored then mirrored.
constexpr size_t BUCKETS_PER_MESH = 2;

/// Compact the geometry once its holes are more than this fraction (1 over it) of the stream.
constexpr size_t COMPACTION_HOLE_DIVISOR = 2;

/// RenderToImage() returns RGBA, a byte a channel.
constexpr size_t BYTES_PER_PIXEL = 4;

/// Normalised device coordinates run from -1 to 1.
constexpr float NDC_SPAN = 2;

/// Returns the ANTIALIASING_CHOICES the GPU can do, judged by the sample count test, in their order.
template <class Supported>
[[nodiscard]] std::vector<AntialiasingChoice> OfferedAntialiasing( const Supported & supported ) {
  auto offered = std::vector<AntialiasingChoice>{};
  for ( const AntialiasingChoice & choice : SDLGPURenderSystem2D::ANTIALIASING_CHOICES )
    if ( choice.samples == 1 || supported( choice.samples ) ) offered.push_back( choice );
  return offered;
}

/// Returns the last offered choice with no more than DEFAULT_SAMPLES samples. Off is always offered and has one.
[[nodiscard]] OptionChoice DefaultAntialiasing( const std::vector<AntialiasingChoice> & offered ) {
  auto index = uint32_t{ 0 };
  for ( size_t i = 0; i < offered.size(); ++i )
    if ( offered[i].samples <= DEFAULT_SAMPLES ) index = static_cast<uint32_t>( i );
  return OptionChoice{ index };
}

/// Returns ANTIALIASING's domain: the offered choices, by key and label.
[[nodiscard]] ChoiceDomain AntialiasingDomain( const std::vector<AntialiasingChoice> & offered ) {
  auto domain = ChoiceDomain{};
  for ( const AntialiasingChoice & choice : offered )
    domain.choices.push_back( MenuText{ .key = std::string{ choice.key }, .label = std::string{ choice.label } } );
  return domain;
}

/// Returns the samples per pixel of each offered choice, in the same order.
[[nodiscard]] std::vector<uint32_t> SamplesOf( const std::vector<AntialiasingChoice> & offered ) {
  auto samples = std::vector<uint32_t>{};
  for ( const AntialiasingChoice & choice : offered )
    samples.push_back( choice.samples );
  return samples;
}

// SDLGPURenderTarget2D::presentMode_ starts as 0, which must be the mode SDL claims windows with.
static_assert( SDL_GPU_PRESENTMODE_VSYNC == 0 );

/// Releases a fence of the device it holds.
struct FenceDeleter {
  SDL_GPUDevice * device{ nullptr };

  void operator()( SDL_GPUFence * fence ) const noexcept {
    SDL_ReleaseGPUFence( device, fence );
  }
};

/// Returns whether the instance is mirrored: an odd number of negative scale components reverses its winding.
[[nodiscard]] bool IsMirrored( const gfx::MeshInstance & instance ) noexcept {
  return ( instance.scale[0] < 0 ) != ( instance.scale[1] < 0 );
}

/// Returns the index in FormatPipeline::pipelines of the pipeline for translucent or opaque, mirrored or unmirrored
/// instances.
[[nodiscard]] size_t PipelineIndex( bool translucent, bool mirrored ) noexcept {
  return ( translucent ? TRANSLUCENT_PIPELINE_OFFSET : 0 ) + ( mirrored ? MIRRORED_PIPELINE_OFFSET : 0 );
}

/// Returns SDL's name for a sample count of 1, 2, 4 or 8.
[[nodiscard]] SDL_GPUSampleCount SampleCountOf( uint32_t samples ) noexcept {
  const auto found = std::ranges::find( SAMPLE_COUNT_NAMES, samples, &SampleCountName::samples );
  return found == SAMPLE_COUNT_NAMES.end() ? SDL_GPU_SAMPLECOUNT_1 : found->sdlCount;
}

}

void SDLGPURenderSystem2D::DeviceDeleter::operator()( SDL_GPUDevice * device ) const noexcept {
  SDL_DestroyGPUDevice( device );
}

void SDLGPURenderSystem2D::ShaderDeleter::operator()( SDL_GPUShader * shader ) const noexcept {
  SDL_ReleaseGPUShader( device, shader );
}

void SDLGPURenderSystem2D::PipelineDeleter::operator()( SDL_GPUGraphicsPipeline * pipeline ) const noexcept {
  SDL_ReleaseGPUGraphicsPipeline( device, pipeline );
}

void SDLGPURenderSystem2D::BufferDeleter::operator()( SDL_GPUBuffer * buffer ) const noexcept {
  SDL_ReleaseGPUBuffer( device, buffer );
}

void SDLGPURenderSystem2D::TransferBufferDeleter::operator()( SDL_GPUTransferBuffer * buffer ) const noexcept {
  SDL_ReleaseGPUTransferBuffer( device, buffer );
}

void SDLGPURenderSystem2D::CommandBufferSubmitter::operator()( SDL_GPUCommandBuffer * commandBuffer ) const noexcept {
  SDL_SubmitGPUCommandBuffer( commandBuffer );
}

void SDLGPURenderSystem2D::TextureDeleter::operator()( SDL_GPUTexture * texture ) const noexcept {
  SDL_ReleaseGPUTexture( device, texture );
}

SDLGPURenderSystem2D::SDLGPURenderSystem2D( EntityRegistry & registry, SDLWindowManager & windows, ConfigManager & config )
  : gfx::RenderSystem2D{ registry, windows }
  , windows_{ windows }
  , config_{ config.HandlerFor( gfx::GraphicsConfigName( BACKEND_ID ) ) } {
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
  info.entrypoint          = VERTEX_ENTRY_POINT;
  info.stage               = SDL_GPU_SHADERSTAGE_VERTEX;
  info.num_uniform_buffers = VERTEX_UNIFORM_BUFFERS;
  vertexShader_            = Shader{ SDL_CreateGPUShader( device_.get(), &info ), ShaderDeleter{ device_.get() } };
  if ( vertexShader_ == nullptr )
    util::Fail( "Could not create the mesh vertex shader: {}", SDL_GetError() );

  info.code                = fragment.data();
  info.code_size           = fragment.size();
  info.entrypoint          = FRAGMENT_ENTRY_POINT;
  info.stage               = SDL_GPU_SHADERSTAGE_FRAGMENT;
  info.num_uniform_buffers = FRAGMENT_UNIFORM_BUFFERS;
  fragmentShader_          = Shader{ SDL_CreateGPUShader( device_.get(), &info ), ShaderDeleter{ device_.get() } };
  if ( fragmentShader_ == nullptr )
    util::Fail( "Could not create the mesh fragment shader: {}", SDL_GetError() );

  // SDL guarantees one of the two. D32_FLOAT holds every instance depth exactly; D24_UNORM keeps them apart too.
  for ( const SDL_GPUTextureFormat format : { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D24_UNORM } ) {
    if ( SDL_GPUTextureSupportsFormat( device_.get(), format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET ) ) {
      depthFormat_ = format;
      break;
    }
  }
  if ( !depthFormat_ ) util::Fail( "The GPU supports neither D32_FLOAT nor D24_UNORM depth targets." );

  // Every format drawn at once must take a count for it to be offered. The default is the most up to 4.
  const auto formats   = std::array{ IMAGE_FORMAT, SWAPCHAIN_FORMAT, static_cast<SDL_GPUTextureFormat>( *depthFormat_ ) };
  const auto supported = [&]( uint32_t samples ) {
    return std::ranges::all_of( formats, [&]( SDL_GPUTextureFormat format ) {
      return SDL_GPUTextureSupportsSampleCount( device_.get(), format, SampleCountOf( samples ) );
    } );
  };
  const std::vector<AntialiasingChoice> offered       = OfferedAntialiasing( supported );
  const OptionChoice                    defaultChoice = DefaultAntialiasing( offered );
  antialiasingSamples_                                = SamplesOf( offered );
  sampleCount_                                        = antialiasingSamples_[defaultChoice.index];

  // The descriptors are in ID order: ANTIALIASING, then VSYNC.
  options_ = OptionSet( std::vector<OptionDescriptor>{
    {
      .text         = { .key = std::string{ ANTIALIASING_KEY }, .label = std::string{ ANTIALIASING_LABEL } },
      .domain       = AntialiasingDomain( offered ),
      .defaultValue = defaultChoice,
    },
    {
      .text         = { .key = std::string{ VSYNC_KEY }, .label = std::string{ VSYNC_LABEL } },
      .domain       = BoolDomain{},
      .defaultValue = true,
    },
  } );

  // Outside a frame and with no window claimed, so each saved choice is simply put into use.
  configMessages_ = LoadOptions( *this, config_ );

  windows_.AddObserver( *this );
}

SDLGPURenderSystem2D::~SDLGPURenderSystem2D() {
  // Targets and meshes first, while the frame, the device and the window manager are still here.
  ReleaseResources();
  commandBuffer_.reset();
  SDL_WaitForGPUIdle( device_.get() );
  windows_.RemoveObserver( *this );
}

const char * SDLGPURenderSystem2D::DriverName() const {
  return SDL_GetGPUDeviceDriver( device_.get() );
}

size_t SDLGPURenderSystem2D::TargetCount() const noexcept {
  return targets_.size();
}

std::string_view SDLGPURenderSystem2D::BackendID() const noexcept {
  return BACKEND_ID;
}

Options & SDLGPURenderSystem2D::GetOptions() {
  return *this;
}

std::expected<void, std::string> SDLGPURenderSystem2D::SaveConfig() {
  return SaveOptions( *this, config_ );
}

std::expected<void, std::string> SDLGPURenderSystem2D::RestoreDefaults() {
  return RestoreDefaultOptions( *this, config_ );
}

std::vector<std::string> SDLGPURenderSystem2D::TakeBackendConfigMessages() {
  return std::exchange( configMessages_, {} );
}

uint32_t SDLGPURenderSystem2D::SampleCount() const noexcept {
  return sampleCount_;
}

float SDLGPURenderSystem2D::InstanceDepth( size_t index ) noexcept {
  return 1.0f - static_cast<float>( index + 1 ) * DEPTH_STEP;
}

size_t SDLGPURenderSystem2D::StoredVertexCount() const noexcept {
  return positions_.data.size();
}

void SDLGPURenderSystem2D::UploadMesh( gfx::MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  if ( mesh == 0 ) util::Fail( "Mesh ID 0 is never valid." );
  gfx::ValidateMeshGeometry( positions, indices );

  const size_t index = gfx::MeshIDAllocator::IndexOf( mesh );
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

void SDLGPURenderSystem2D::DiscardMesh( gfx::MeshID mesh ) {
  const MeshRange & range = RangeOf( mesh );
  deadVertices_ += range.vertexCount;
  deadIndices_ += range.indexCount;
  meshes_[gfx::MeshIDAllocator::IndexOf( mesh )] = MeshRange{};

  // Compacting only once the holes outweigh the live geometry keeps its cost amortised over the destroys that made them.
  if ( deadVertices_ * COMPACTION_HOLE_DIVISOR > positions_.data.size() || deadIndices_ * COMPACTION_HOLE_DIVISOR > indices_.data.size() ) Compact();
}

void SDLGPURenderSystem2D::BeginFrame() {
  if ( commandBuffer_ != nullptr ) util::Fail( "BeginFrame() was called during a frame." );

  commandBuffer_ = CommandBuffer{ SDL_AcquireGPUCommandBuffer( device_.get() ) };
  if ( commandBuffer_ == nullptr )
    util::Fail( "Could not acquire a GPU command buffer: {}", SDL_GetError() );
}

std::unique_ptr<gfx::RenderTarget2D> SDLGPURenderSystem2D::CreateWindowTarget( WindowID window ) {
  return std::make_unique<SDLGPURenderTarget2D>( *this, window, windows_.NativeWindow( window ) );
}

void SDLGPURenderSystem2D::EndFrame() {
  if ( commandBuffer_ == nullptr ) util::Fail( "EndFrame() was called outside a frame." );

  for ( SDLGPURenderTarget2D * target : targets_ ) {
    target->texture_  = nullptr;
    target->acquired_ = false;
    target->cleared_  = false;
  }

  if ( !SDL_SubmitGPUCommandBuffer( commandBuffer_.release() ) )
    util::Fail( "Could not submit the frame's GPU commands: {}", SDL_GetError() );

  if ( optionsChanged_ ) ApplyOptions();
}

std::vector<uint8_t> SDLGPURenderSystem2D::RenderToImage( std::array<int32_t, 2> size, const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) {
  if ( commandBuffer_ != nullptr ) util::Fail( "RenderToImage() was called during a frame." );
  if ( size[0] <= 0 || size[1] <= 0 )
    util::Fail( "Image size ( {}, {} ) must be positive.", size[0], size[1] );

  const auto width     = static_cast<uint32_t>( size[0] );
  const auto height    = static_cast<uint32_t>( size[1] );
  const auto byteCount = static_cast<size_t>( width ) * height * BYTES_PER_PIXEL;
  if ( byteCount > std::numeric_limits<uint32_t>::max() )
    util::Fail( "Image size ( {}, {} ) is too large.", size[0], size[1] );

  auto textureInfo                 = SDL_GPUTextureCreateInfo{};
  textureInfo.type                 = SDL_GPU_TEXTURETYPE_2D;
  textureInfo.format               = IMAGE_FORMAT;
  textureInfo.usage                = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  textureInfo.width                = width;
  textureInfo.height               = height;
  textureInfo.layer_count_or_depth = TEXTURE_LAYERS;
  textureInfo.num_levels           = TEXTURE_LEVELS;
  const auto texture               = Texture{ SDL_CreateGPUTexture( device_.get(), &textureInfo ), TextureDeleter{ device_.get() } };
  if ( texture == nullptr )
    util::Fail( "Could not create an offscreen texture: {}", SDL_GetError() );

  const size_t pipeline = PipelineFor( IMAGE_FORMAT );
  auto         targets  = TargetTextures{};
  ReserveTargets( targets, IMAGE_FORMAT, { width, height } );

  const auto downloadInfo = SDL_GPUTransferBufferCreateInfo{ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = static_cast<uint32_t>( byteCount ), .props = 0 };
  const auto download     = TransferBuffer{ SDL_CreateGPUTransferBuffer( device_.get(), &downloadInfo ), TransferBufferDeleter{ device_.get() } };
  if ( download == nullptr )
    util::Fail( "Could not create a download buffer: {}", SDL_GetError() );

  auto commandBuffer = CommandBuffer{ SDL_AcquireGPUCommandBuffer( device_.get() ) };
  if ( commandBuffer == nullptr )
    util::Fail( "Could not acquire a GPU command buffer: {}", SDL_GetError() );

  // Nothing draws into the image afterwards, so its samples can be dropped once resolved.
  const bool multisampled = targets.colour != nullptr;
  const auto target       = DrawTarget{
    .colour      = multisampled ? targets.colour.get() : texture.get(),
    .resolve     = multisampled ? texture.get() : nullptr,
    .depth       = targets.depth.get(),
    .pipeline    = pipeline,
    .size        = { static_cast<float>( width ), static_cast<float>( height ) },
    .clear       = true,
    .keepSamples = false,
  };
  Draw( commandBuffer.get(), target, view, instances );

  SDL_GPUCopyPass * copy      = SDL_BeginGPUCopyPass( commandBuffer.get() );
  auto              source    = SDL_GPUTextureRegion{};
  source.texture              = texture.get();
  source.w                    = width;
  source.h                    = height;
  source.d                    = TEXTURE_LAYERS;
  auto destination            = SDL_GPUTextureTransferInfo{};
  destination.transfer_buffer = download.get();
  SDL_DownloadFromGPUTexture( copy, &source, &destination );
  SDL_EndGPUCopyPass( copy );

  const auto fence = std::unique_ptr<SDL_GPUFence, FenceDeleter>{ SDL_SubmitGPUCommandBufferAndAcquireFence( commandBuffer.release() ), FenceDeleter{ device_.get() } };
  if ( fence == nullptr )
    util::Fail( "Could not submit the offscreen render: {}", SDL_GetError() );

  SDL_GPUFence * fences[] = { fence.get() };
  if ( !SDL_WaitForGPUFences( device_.get(), true, fences, static_cast<uint32_t>( std::size( fences ) ) ) )
    util::Fail( "Could not wait for the offscreen render: {}", SDL_GetError() );

  const void * mapped = SDL_MapGPUTransferBuffer( device_.get(), download.get(), false );
  if ( mapped == nullptr )
    util::Fail( "Could not map the download buffer: {}", SDL_GetError() );

  auto pixels = std::vector<uint8_t>( byteCount );
  std::memcpy( pixels.data(), mapped, byteCount );
  SDL_UnmapGPUTransferBuffer( device_.get(), download.get() );
  return pixels;
}

size_t SDLGPURenderSystem2D::LastDrawCount() const noexcept {
  return batches_.size();
}

size_t SDLGPURenderSystem2D::LastCommandCount() const noexcept {
  return commands_.size();
}

std::span<const OptionDescriptor> SDLGPURenderSystem2D::Descriptors() const {
  return options_.Descriptors();
}

OptionValue SDLGPURenderSystem2D::Get( OptionID option ) const {
  return options_.Get( option );
}

void SDLGPURenderSystem2D::Set( OptionID option, const OptionValue & value ) {
  if ( !options_.Set( option, value ) ) return;

  // A frame draws one way throughout: its pipelines and targets stay until it is submitted.
  optionsChanged_ = true;
  if ( commandBuffer_ == nullptr ) ApplyOptions();
}

void SDLGPURenderSystem2D::ApplyOptions() {
  optionsChanged_ = false;

  const uint32_t samples = antialiasingSamples_[std::get<OptionChoice>( options_.Get( ANTIALIASING ) ).index];
  if ( samples != sampleCount_ ) {
    // Pipelines and targets are made for one count. SDL keeps released ones alive while submitted commands use them.
    sampleCount_ = samples;
    pipelines_.clear();
    for ( SDLGPURenderTarget2D * target : targets_ ) {
      target->pipeline_.reset();
      target->textures_ = TargetTextures{};
    }
  }

  const bool vsync = std::get<bool>( options_.Get( VSYNC ) );
  if ( vsync != vsync_ ) {
    vsync_ = vsync;
    for ( SDLGPURenderTarget2D * target : targets_ )
      if ( target->claimed_ ) target->ApplyPresentMode();
  }
}

void SDLGPURenderSystem2D::OnWindowClosing( WindowID window, SDL_Window * native ) {
  const auto found = std::ranges::find( targets_, native, &SDLGPURenderTarget2D::native_ );
  if ( found != targets_.end() )
    util::Fail( "Window {} was closed while it still has a render target.", window );
}

size_t SDLGPURenderSystem2D::PipelineFor( uint32_t format ) {
  const auto found = std::ranges::find( pipelines_, format, &FormatPipeline::format );
  if ( found != pipelines_.end() ) return static_cast<size_t>( found - pipelines_.begin() );

  const SDL_GPUSampleCount sampleCount = SampleCountOf( sampleCount_ );
  if ( !SDL_GPUTextureSupportsSampleCount( device_.get(), static_cast<SDL_GPUTextureFormat>( format ), sampleCount ) )
    util::Fail( "Texture format {} cannot be drawn with {} samples per pixel.", format, sampleCount_ );

  // Straight alpha, for translucent instances: colour = src * srcAlpha + dst * ( 1 - srcAlpha ), alpha = srcAlpha +
  // dstAlpha * ( 1 - srcAlpha ). Opaque ones would blend to their own colour, so they skip blending.
  auto colourTarget                              = SDL_GPUColorTargetDescription{};
  colourTarget.format                            = static_cast<SDL_GPUTextureFormat>( format );
  colourTarget.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
  colourTarget.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  colourTarget.blend_state.color_blend_op        = SDL_GPU_BLENDOP_ADD;
  colourTarget.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
  colourTarget.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  colourTarget.blend_state.alpha_blend_op        = SDL_GPU_BLENDOP_ADD;

  // Positions come per vertex from the shared stream; everything else per instance, from GPUInstance.
  const SDL_GPUVertexBufferDescription buffers[] = {
    { .slot = POSITION_SLOT, .pitch = sizeof( std::array<float, 2> ), .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX, .instance_step_rate = 0 },
    { .slot = INSTANCE_SLOT, .pitch = sizeof( GPUInstance ), .input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE, .instance_step_rate = 0 },
  };
  const SDL_GPUVertexAttribute attributes[] = {
    { .location = POSITION_LOCATION, .buffer_slot = POSITION_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = 0 },
    { .location = INSTANCE_POSITION_LOCATION, .buffer_slot = INSTANCE_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof( GPUInstance, position ) },
    { .location = SCALE_LOCATION, .buffer_slot = INSTANCE_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof( GPUInstance, scale ) },
    { .location = COLOUR_LOCATION, .buffer_slot = INSTANCE_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof( GPUInstance, colour ) },
    { .location = ROTATION_LOCATION, .buffer_slot = INSTANCE_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, .offset = offsetof( GPUInstance, rotation ) },
    { .location = DEPTH_LOCATION, .buffer_slot = INSTANCE_SLOT, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, .offset = offsetof( GPUInstance, depth ) },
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
  info.target_info.num_color_targets                 = COLOUR_TARGET_COUNT;
  info.target_info.depth_stencil_format              = static_cast<SDL_GPUTextureFormat>( *depthFormat_ );
  info.target_info.has_depth_stencil_target          = true;
  info.multisample_state.sample_count                = sampleCount;

  // Nearer instances have smaller depths, and every instance's depth is distinct, so LESS keeps exactly the nearest.
  info.depth_stencil_state.compare_op        = SDL_GPU_COMPAREOP_LESS;
  info.depth_stencil_state.enable_depth_test = true;

  auto formatPipeline = FormatPipeline{ .format = format, .pipelines = {} };
  for ( const bool translucent : { false, true } ) {
    for ( const bool mirrored : { false, true } ) {
      colourTarget.blend_state.enable_blend       = translucent;
      info.depth_stencil_state.enable_depth_write = !translucent;

      // SDL_GPU's clip space is y-up on every driver (its Vulkan driver flips the viewport), and the view transform
      // only scales and moves, so a triangle counter-clockwise in world space is counter-clockwise on screen too.
      info.rasterizer_state.front_face = mirrored ? SDL_GPU_FRONTFACE_CLOCKWISE : SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;

      Pipeline & pipeline = formatPipeline.pipelines[PipelineIndex( translucent, mirrored )];
      pipeline            = Pipeline{ SDL_CreateGPUGraphicsPipeline( device_.get(), &info ), PipelineDeleter{ device_.get() } };
      if ( pipeline == nullptr )
        util::Fail( "Could not create a mesh pipeline: {}", SDL_GetError() );
    }
  }

  pipelines_.push_back( std::move( formatPipeline ) );
  return pipelines_.size() - 1;
}

void SDLGPURenderSystem2D::ReserveTargets( TargetTextures & targets, uint32_t format, std::array<uint32_t, 2> size ) {
  if ( targets.depth != nullptr && targets.size == size ) return;

  // The old textures go first, so a resize never holds both sizes. SDL keeps them alive while earlier commands use them.
  targets = TargetTextures{};

  auto info                 = SDL_GPUTextureCreateInfo{};
  info.type                 = SDL_GPU_TEXTURETYPE_2D;
  info.width                = size[0];
  info.height               = size[1];
  info.layer_count_or_depth = TEXTURE_LAYERS;
  info.num_levels           = TEXTURE_LEVELS;
  info.sample_count         = SampleCountOf( sampleCount_ );

  auto colour = Texture{ nullptr, TextureDeleter{ device_.get() } };
  if ( sampleCount_ > 1 ) {
    info.format = static_cast<SDL_GPUTextureFormat>( format );
    info.usage  = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    colour      = Texture{ SDL_CreateGPUTexture( device_.get(), &info ), TextureDeleter{ device_.get() } };
    if ( colour == nullptr )
      util::Fail( "Could not create a {} x {} multisampled colour texture: {}", size[0], size[1], SDL_GetError() );
  }

  info.format = static_cast<SDL_GPUTextureFormat>( *depthFormat_ );
  info.usage  = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
  auto depth  = Texture{ SDL_CreateGPUTexture( device_.get(), &info ), TextureDeleter{ device_.get() } };
  if ( depth == nullptr )
    util::Fail( "Could not create a {} x {} depth texture: {}", size[0], size[1], SDL_GetError() );

  targets = TargetTextures{ .colour = std::move( colour ), .depth = std::move( depth ), .size = size };
}

void SDLGPURenderSystem2D::CheckMesh( gfx::MeshID mesh ) const {
  const size_t index = gfx::MeshIDAllocator::IndexOf( mesh );
  if ( mesh == 0 || index >= meshes_.size() || meshes_[index].id != mesh )
    util::Fail( "Mesh {} does not exist.", mesh );
}

const SDLGPURenderSystem2D::MeshRange & SDLGPURenderSystem2D::RangeOf( gfx::MeshID mesh ) const {
  CheckMesh( mesh );
  return meshes_[gfx::MeshIDAllocator::IndexOf( mesh )];
}

void SDLGPURenderSystem2D::Compact() {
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

size_t SDLGPURenderSystem2D::BucketOf( const gfx::MeshInstance & instance ) const noexcept {
  return ( IsMirrored( instance ) ? meshes_.size() : 0 ) + gfx::MeshIDAllocator::IndexOf( instance.mesh );
}

void SDLGPURenderSystem2D::AddCommand( const MeshRange & range, uint32_t instanceCount, uint32_t firstInstance, bool translucent, bool mirrored ) {
  commands_.push_back( DrawCommand{
    .indexCount    = range.indexCount,
    .instanceCount = instanceCount,
    .firstIndex    = range.firstIndex,
    .vertexOffset  = static_cast<int32_t>( range.firstVertex ),
    .firstInstance = firstInstance,
  } );

  // Each change of pipeline ends one indirect draw and starts another.
  if ( batches_.empty() || batches_.back().translucent != translucent || batches_.back().mirrored != mirrored )
    batches_.push_back( DrawBatch{ .firstCommand = static_cast<uint32_t>( commands_.size() - 1 ), .commandCount = 0, .translucent = translucent, .mirrored = mirrored } );
  ++batches_.back().commandCount;
}

void SDLGPURenderSystem2D::BuildCommands( std::span<const gfx::MeshInstance> instances ) {
  commands_.clear();
  batches_.clear();
  if ( instances.size() > MAX_INSTANCES_PER_RENDER )
    util::Fail( "{} instances are more than one draw can keep apart in depth ({}).", instances.size(), MAX_INSTANCES_PER_RENDER );

  // A counting sort: count the opaque instances in each bucket, then turn the counts into where each bucket starts.
  // Buckets go unmirrored then mirrored, so each mirroring's commands are consecutive and draw as one batch.
  bucketStarts_.assign( BUCKETS_PER_MESH * meshes_.size(), 0 );
  opaqueCount_ = 0;
  for ( const gfx::MeshInstance & instance : instances ) {
    CheckMesh( instance.mesh ); // Fails for a mesh that does not exist, before anything is drawn.
    if ( !gfx::IsOpaque( instance ) ) continue;

    ++bucketStarts_[BucketOf( instance )];
    ++opaqueCount_;
  }

  auto next = uint32_t{ 0 };
  for ( size_t bucket = 0; bucket < bucketStarts_.size(); ++bucket ) {
    const uint32_t count  = bucketStarts_[bucket];
    bucketStarts_[bucket] = next;
    if ( count == 0 ) continue;

    AddCommand( meshes_[bucket % meshes_.size()], count, next, false, bucket >= meshes_.size() );
    next += count;
  }

  // Translucent instances keep their order, after the opaque ones in the instance buffer.
  const gfx::MeshInstance * previous = nullptr;
  for ( const gfx::MeshInstance & instance : instances ) {
    if ( gfx::IsOpaque( instance ) ) continue;

    const bool mirrored = IsMirrored( instance );
    if ( previous != nullptr && previous->mesh == instance.mesh && IsMirrored( *previous ) == mirrored )
      ++commands_.back().instanceCount;
    else
      AddCommand( RangeOf( instance.mesh ), 1, next, true, mirrored );
    previous = &instance;
    ++next;
  }
}

void SDLGPURenderSystem2D::WriteInstances( std::byte * destination, std::span<const gfx::MeshInstance> instances ) {
  const auto write = [&]( size_t slot, size_t index ) {
    const gfx::MeshInstance & instance = instances[index];
    const auto                gpu      = GPUInstance{ .position = instance.position, .scale = instance.scale, .colour = instance.colour, .rotation = instance.rotation, .depth = InstanceDepth( index ) };
    std::memcpy( destination + slot * sizeof( GPUInstance ), &gpu, sizeof( gpu ) );
  };

  // Walking down from the top fills each bucket front to back.
  for ( size_t index = instances.size(); index-- > 0; )
    if ( gfx::IsOpaque( instances[index] ) ) write( bucketStarts_[BucketOf( instances[index] )]++, index );

  size_t slot = opaqueCount_;
  for ( size_t index = 0; index < instances.size(); ++index )
    if ( !gfx::IsOpaque( instances[index] ) ) write( slot++, index );
}

bool SDLGPURenderSystem2D::Reserve( Buffer & buffer, size_t & capacity, size_t count, size_t elementSize, uint32_t usage ) {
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

void SDLGPURenderSystem2D::ReserveUpload( size_t bytes ) {
  if ( bytes <= uploadCapacity_ ) return;
  if ( bytes > MAX_BUFFER_BYTES )
    util::Fail( "{} bytes are more than one upload can take.", bytes );

  const size_t capacity = std::min( std::bit_ceil( std::max( bytes, MIN_CAPACITY * sizeof( gfx::MeshInstance ) ) ), MAX_BUFFER_BYTES );
  const auto   info     = SDL_GPUTransferBufferCreateInfo{ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = static_cast<uint32_t>( capacity ), .props = 0 };
  auto         upload   = TransferBuffer{ SDL_CreateGPUTransferBuffer( device_.get(), &info ), TransferBufferDeleter{ device_.get() } };
  if ( upload == nullptr )
    util::Fail( "Could not create an upload buffer of {} bytes: {}", capacity, SDL_GetError() );

  uploadBuffer_   = std::move( upload );
  uploadCapacity_ = capacity;
}

void SDLGPURenderSystem2D::Draw( SDL_GPUCommandBuffer * commandBuffer, const DrawTarget & target, const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) {
  BuildCommands( instances );

  if ( !instances.empty() ) {
    // A replaced geometry buffer starts empty, so its whole stream is uploaded again.
    if ( Reserve( positions_.buffer, positions_.capacity, positions_.data.size(), sizeof( positions_.data[0] ), SDL_GPU_BUFFERUSAGE_VERTEX ) ) positions_.uploaded = 0;
    if ( Reserve( indices_.buffer, indices_.capacity, indices_.data.size(), sizeof( indices_.data[0] ), SDL_GPU_BUFFERUSAGE_INDEX ) ) indices_.uploaded = 0;
    Reserve( instanceBuffer_, instanceCapacity_, instances.size(), sizeof( GPUInstance ), SDL_GPU_BUFFERUSAGE_VERTEX );
    Reserve( indirectBuffer_, indirectCapacity_, commands_.size(), sizeof( DrawCommand ), SDL_GPU_BUFFERUSAGE_INDIRECT );

    // One transfer buffer carries, in order: new positions, new indices, the instances and the draw commands. Every
    // element size is a multiple of 4 bytes, so each part stays aligned.
    const std::span<const std::array<float, 2>> newPositions  = std::span{ positions_.data }.subspan( positions_.uploaded );
    const std::span<const uint32_t>             newIndices    = std::span{ indices_.data }.subspan( indices_.uploaded );
    const std::span<const DrawCommand>          commands      = commands_;
    const size_t                                indexStart    = newPositions.size_bytes();
    const size_t                                instanceStart = indexStart + newIndices.size_bytes();
    const size_t                                commandStart  = instanceStart + instances.size() * sizeof( GPUInstance );
    const size_t                                bytes         = commandStart + commands.size_bytes();
    ReserveUpload( bytes );

    // Cycling gives a fresh transfer buffer if an earlier upload still uses it.
    auto * mapped = static_cast<std::byte *>( SDL_MapGPUTransferBuffer( device_.get(), uploadBuffer_.get(), true ) );
    if ( mapped == nullptr )
      util::Fail( "Could not map the upload buffer: {}", SDL_GetError() );
    std::memcpy( mapped, newPositions.data(), newPositions.size_bytes() );
    std::memcpy( mapped + indexStart, newIndices.data(), newIndices.size_bytes() );
    WriteInstances( mapped + instanceStart, instances );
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
    upload( instanceStart, instanceBuffer_.get(), 0, instances.size() * sizeof( GPUInstance ), true );
    upload( commandStart, indirectBuffer_.get(), 0, commands.size_bytes(), true );
    SDL_EndGPUCopyPass( copy );

    positions_.uploaded = positions_.data.size();
    indices_.uploaded   = indices_.data.size();
  }

  // Cycling the multisampled texture when it is cleared lets SDL hand out a fresh one rather than reuse one an earlier
  // frame may still be drawing into. Swapchain and image textures are fresh already.
  auto colourTarget            = SDL_GPUColorTargetInfo{};
  colourTarget.texture         = target.colour;
  colourTarget.clear_color     = SDL_FColor{ view.clearColour[0], view.clearColour[1], view.clearColour[2], view.clearColour[3] };
  colourTarget.load_op         = target.clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
  colourTarget.cycle           = target.clear && target.resolve != nullptr;
  colourTarget.resolve_texture = target.resolve;
  if ( target.resolve == nullptr )
    colourTarget.store_op = SDL_GPU_STOREOP_STORE;
  else
    colourTarget.store_op = target.keepSamples ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_RESOLVE;

  // Each Draw() starts its depth afresh, so a later Render() into the same window draws over everything before it.
  auto depthTarget             = SDL_GPUDepthStencilTargetInfo{};
  depthTarget.texture          = target.depth;
  depthTarget.clear_depth      = CLEAR_DEPTH;
  depthTarget.load_op          = SDL_GPU_LOADOP_CLEAR;
  depthTarget.store_op         = SDL_GPU_STOREOP_DONT_CARE;
  depthTarget.stencil_load_op  = SDL_GPU_LOADOP_DONT_CARE;
  depthTarget.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  depthTarget.cycle            = true;

  SDL_GPURenderPass * pass = SDL_BeginGPURenderPass( commandBuffer, &colourTarget, COLOUR_TARGET_COUNT, &depthTarget );
  if ( pass == nullptr )
    util::Fail( "Could not begin a render pass: {}", SDL_GetError() );

  if ( !batches_.empty() ) {
    // NDC_SPAN * zoom / size maps target coordinates (zoom per world unit) onto normalised device coordinates' span.
    const auto uniforms = ViewUniforms{
      .cameraPosition = view.position,
      .ndcPerUnit     = { NDC_SPAN * view.zoom / target.size[0], NDC_SPAN * view.zoom / target.size[1] },
    };
    const SDL_GPUBufferBinding vertexBuffers[] = {
      { .buffer = positions_.buffer.get(), .offset = 0 },
      { .buffer = instanceBuffer_.get(), .offset = 0 },
    };
    const auto             indexBuffer = SDL_GPUBufferBinding{ .buffer = indices_.buffer.get(), .offset = 0 };
    const FormatPipeline & pipelines   = pipelines_[target.pipeline];

    for ( const DrawBatch & batch : batches_ ) {
      SDL_BindGPUGraphicsPipeline( pass, pipelines.pipelines[PipelineIndex( batch.translucent, batch.mirrored )].get() );
      SDL_BindGPUVertexBuffers( pass, POSITION_SLOT, vertexBuffers, static_cast<uint32_t>( std::size( vertexBuffers ) ) );
      SDL_BindGPUIndexBuffer( pass, &indexBuffer, SDL_GPU_INDEXELEMENTSIZE_32BIT );
      SDL_PushGPUVertexUniformData( commandBuffer, VIEW_UNIFORM_SLOT, &uniforms, sizeof( uniforms ) );
      SDL_DrawGPUIndexedPrimitivesIndirect( pass, indirectBuffer_.get(), static_cast<uint32_t>( batch.firstCommand * sizeof( DrawCommand ) ), batch.commandCount );
    }
  }

  SDL_EndGPURenderPass( pass );
}

SDLGPURenderTarget2D::SDLGPURenderTarget2D( SDLGPURenderSystem2D & system, WindowID window, SDL_Window * native )
  : system_{ system }
  , window_{ window }
  , native_{ native } {
  system_.targets_.push_back( this );
}

SDLGPURenderTarget2D::~SDLGPURenderTarget2D() {
  // The window is still open, as targets must be destroyed first.
  if ( claimed_ ) SDL_ReleaseWindowFromGPUDevice( system_.device_.get(), native_ );
  std::erase( system_.targets_, this );
}

bool SDLGPURenderTarget2D::IsClaimed() const noexcept {
  return claimed_;
}

std::optional<bool> SDLGPURenderTarget2D::WaitsForVsync() const {
  if ( !claimed_ ) return std::nullopt;

  return presentMode_ == static_cast<uint32_t>( SDL_GPU_PRESENTMODE_VSYNC );
}

std::optional<std::array<uint32_t, 2>> SDLGPURenderTarget2D::TextureSize() const {
  if ( !claimed_ || textures_.depth == nullptr ) return std::nullopt;

  return textures_.size;
}

void SDLGPURenderTarget2D::Render( const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) {
  if ( system_.commandBuffer_ == nullptr ) util::Fail( "Render() was called outside a frame." );
  if ( !Claim() ) return;

  if ( !acquired_ ) {
    // Blocks until the window can take a frame, which is what paces the loop to vsync. The texture's own size, not the
    // window's, is what the textures must match: the swapchain may lag a resize.
    auto textureWidth  = uint32_t{ 0 };
    auto textureHeight = uint32_t{ 0 };
    if ( !SDL_WaitAndAcquireGPUSwapchainTexture( system_.commandBuffer_.get(), native_, &texture_, &textureWidth, &textureHeight ) )
      util::Fail( "Could not acquire window {}'s swapchain texture: {}", window_, SDL_GetError() );
    acquired_ = true;

    if ( texture_ != nullptr ) {
      if ( !pipeline_ ) pipeline_ = system_.PipelineFor( SDL_GetGPUSwapchainTextureFormat( system_.device_.get(), native_ ) );
      system_.ReserveTargets( textures_, system_.pipelines_[*pipeline_].format, { textureWidth, textureHeight } );
    }
  }

  // SDL gives no texture while the window is minimised or has no area.
  if ( texture_ == nullptr ) return;

  auto width  = 0;
  auto height = 0;
  if ( !SDL_GetWindowSize( native_, &width, &height ) )
    util::Fail( "Could not get window {}'s size: {}", window_, SDL_GetError() );
  if ( width <= 0 || height <= 0 ) return;

  // A later Render() of the window this frame loads the multisampled colour, so it is always kept.
  const bool multisampled = textures_.colour != nullptr;
  const auto target       = SDLGPURenderSystem2D::DrawTarget{
    .colour      = multisampled ? textures_.colour.get() : texture_,
    .resolve     = multisampled ? texture_ : nullptr,
    .depth       = textures_.depth.get(),
    .pipeline    = *pipeline_,
    .size        = { static_cast<float>( width ), static_cast<float>( height ) },
    .clear       = !cleared_,
    .keepSamples = true,
  };
  system_.Draw( system_.commandBuffer_.get(), target, view, instances );
  cleared_ = true;
}

bool SDLGPURenderTarget2D::Claim() {
  if ( claimed_ ) return true;

  // SDL 3.4's Vulkan driver reports success for a window it cannot make a swapchain for yet (minimised or with no
  // area) without recording the claim, so such windows wait to be claimed until they can be drawn.
  auto width  = 0;
  auto height = 0;
  if ( !SDL_GetWindowSizeInPixels( native_, &width, &height ) )
    util::Fail( "Could not get window {}'s size: {}", window_, SDL_GetError() );
  if ( ( SDL_GetWindowFlags( native_ ) & SDL_WINDOW_MINIMIZED ) != 0 || width <= 0 || height <= 0 ) return false;

  if ( !SDL_ClaimWindowForGPUDevice( system_.device_.get(), native_ ) )
    util::Fail( "Could not claim window {} for the GPU: {}", window_, SDL_GetError() );

  claimed_ = true;
  if ( !system_.vsync_ ) ApplyPresentMode();
  return true;
}

void SDLGPURenderTarget2D::ApplyPresentMode() {
  // Mailbox replaces the queued frame rather than tearing, so it is preferred to immediate; vsync is always supported.
  auto mode = SDL_GPU_PRESENTMODE_VSYNC;
  if ( !system_.vsync_ ) {
    for ( const SDL_GPUPresentMode unsynced : { SDL_GPU_PRESENTMODE_MAILBOX, SDL_GPU_PRESENTMODE_IMMEDIATE } ) {
      if ( SDL_WindowSupportsGPUPresentMode( system_.device_.get(), native_, unsynced ) ) {
        mode = unsynced;
        break;
      }
    }
  }
  if ( static_cast<uint32_t>( mode ) == presentMode_ ) return;

  // A refusal is no reason to stop rendering: the window keeps presenting as it did.
  if ( !SDL_SetGPUSwapchainParameters( system_.device_.get(), native_, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode ) ) {
    SDL_LogWarn( SDL_LOG_CATEGORY_GPU, "Could not change window %u's present mode: %s", window_, SDL_GetError() );
    return;
  }
  presentMode_ = static_cast<uint32_t>( mode );
}

std::unique_ptr<gfx::RenderSystem2D> MakeSDLGPURenderSystem2D( EntityRegistry & registry, SDLWindowManager & windows, ConfigManager & config ) {
  return std::make_unique<SDLGPURenderSystem2D>( registry, windows, config );
}

}
