#pragma once

#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/Options.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/RenderSystem2D.hpp"
#include "skye/gfx/RenderTarget2D.hpp"
#include "skye/sdl/SDLWindowManager.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

/// Forward-declared so this header does not pull in SDL.
struct SDL_GPUBuffer;
struct SDL_GPUCommandBuffer;
struct SDL_GPUDevice;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPUShader;
struct SDL_GPUTexture;
struct SDL_GPUTransferBuffer;
struct SDL_Window;

namespace skye::sdl {

class SDLGPURenderTarget2D;

/// RenderSystem2D backed by SDL 3's GPU API (SDL_GPU), which runs on Direct3D 12, Vulkan or Metal; it ships SPIR-V and
/// DXIL shaders, so Direct3D 12 and Vulkan.
///
/// Meshes share GPU buffers: one vertex buffer per vertex attribute stream (today only positions) and one index buffer,
/// each mesh recording where its vertices and indices start. A CPU copy of the streams is kept; new meshes are appended
/// and uploaded before the next draw that needs them. Destroyed meshes leave holes until the holes outgrow the live
/// geometry, when the copy is compacted and uploaded whole, so memory stays within about twice the live geometry plus
/// the GPU buffers' power-of-two rounding. The buffers grow as needed and are kept.
///
/// Each frame is one command buffer. Each Render() is one render pass over a depth buffer it clears first, drawing:
/// - The opaque instances (see IsOpaque()), with depth testing and writing and no blending. A counting sort groups
///   them by mirroring and mesh, so they make one draw command per (mesh, mirroring) pair in use however they
///   interleave, and within a command they go front to back, so hidden fragments fail the depth test early.
/// - Then the translucent instances, in span order, alpha-blended and depth-tested against the opaque ones, without
///   writing depth. Each run of consecutive ones sharing a mesh and mirroring is one draw command.
///
/// Each instance's depth comes from its place in the span (see InstanceDepth()): later instances are nearer, so the
/// result is exactly that of drawing the span in order. Since only the place counts, sparse layer values waste no
/// precision. The depth buffer is D32_FLOAT, or D24_UNORM where that is all the GPU has; both keep every such depth
/// distinct up to MAX_INSTANCES_PER_RENDER instances.
/// A Render() uploads its instances, reordered and with their depths, to a per-instance vertex buffer, and its draw
/// commands to an indirect buffer, then draws them with SDL_DrawGPUIndexedPrimitivesIndirect(): once per run of
/// consecutive commands sharing a pipeline. There are four pipelines, opaque or translucent and unmirrored or mirrored
/// (mirrored instances need the opposite front face), so with nothing mirrored a Render() is at most two indirect
/// draws, one per pass; the opaque pass is at most two whatever is mirrored, the translucent one one more per change of
/// mirroring between its runs. Instance data is read through the input assembler (instance-rate vertex attributes),
/// which honours each command's first instance on Direct3D 12 and Vulkan alike; SV_InstanceID would not, as Direct3D 12
/// does not add it.
///
/// Rendering is multisampled (the ANTIALIASING option, 4 samples per pixel by default): each Render() draws into a
/// multisampled colour texture and resolves it into the window's swapchain texture; without multisampling it draws into
/// the swapchain texture directly. A target's colour and depth textures are made the first time it is drawn, sized to
/// its swapchain texture, and remade when that size changes. RenderToImage() makes its own for each image, so it draws
/// the same way.
///
/// The hooks RenderSystem2D calls (UploadMesh(), DiscardMesh(), BeginFrame(), EndFrame() and CreateWindowTarget()) are
/// protected, as in every backend: games use only the RenderSystem2D interface. The class is not final so that tests
/// can derive from it and expose the hooks to drive the backend directly.
///
/// One SDLGPURenderTarget2D per window (see CreateWindowTarget()) holds the window's SDL_Window, so drawing never looks
/// a window up. It claims the window for the GPU lazily, the first time it is rendered, presenting with vsync unless
/// the VSYNC option is off, so rendering paces the app loop to the display, and releases the claim when destroyed. A window
/// that is minimised or has no area gets no swapchain texture (or is not claimed until it has one), and rendering into
/// it does nothing. Closing a window that still has a target is a bug: the window manager fails (RenderSystem2D claims
/// the window), and this system observes it as well, to fail when the manager closes windows itself. Targets share the
/// system's instance and indirect buffers, which a Render() fills and draws in the frame's command buffer before the
/// next one refills them.
/// The window manager must outlive this system, and every target must be destroyed before it. Windows must not be
/// closed during a frame (between BeginFrame() and EndFrame()), nor targets destroyed during one in which they were rendered.
///
/// Options (see GetOptions(), backend ID "sdl_gpu"):
/// - ANTIALIASING, key "antialiasing": a choice of "off" and the MSAA sample counts "msaa2", "msaa4" and "msaa8" that
///   every format drawn at once (RenderToImage()'s, the usual swapchain format and the depth format) supports here;
///   only those are offered. The default is "msaa4", or the most samples below 4 the GPU can do.
/// - VSYNC, key "vsync": whether to present with vsync (true by default). Off, each window presents with mailbox (no
///   tearing, unthrottled) where its swapchain supports it, else immediate, else still vsync: SDL can only tell what a
///   window supports once it is claimed, so the option is always offered and SDLGPURenderTarget2D::WaitsForVsync() says
///   what a window got.
///
/// The options are saved in the backend's own config file, named by GraphicsConfigName() (kept under the default root
/// in config/graphics/), one "key = value" line per option that differs from its default, such as "antialiasing = off". The
/// constructor reads it once the options are described, so the first frame uses the saved choices; values this device
/// cannot do (such as "msaa8" on a GPU without it) keep their defaults and are reported through TakeConfigMessages().
/// SaveConfig() writes only the options that differ from their defaults, so the others follow this device's defaults
/// next time.
/// A change made outside a frame takes effect at once; one made during a frame (between BeginFrame() and EndFrame())
/// takes effect once EndFrame() has submitted it, so a frame is drawn one way throughout. Changing ANTIALIASING drops
/// every pipeline and window target, which are remade at the new count as they are next drawn.
/// Not thread-safe: SDL requires every call on the main thread.
class SDLGPURenderSystem2D : public gfx::RenderSystem2D, private Options, private SDLWindowObserver {
private:
  friend class SDLGPURenderTarget2D;

  /// Destroys the GPU device.
  struct DeviceDeleter {
    void operator()( SDL_GPUDevice * device ) const noexcept;
  };

  /// Releases a shader of the device it holds. Defined where SDL is included.
  struct ShaderDeleter {
    SDL_GPUDevice * device{ nullptr };
    void            operator()( SDL_GPUShader * shader ) const noexcept;
  };

  /// Releases a graphics pipeline of the device it holds.
  struct PipelineDeleter {
    SDL_GPUDevice * device{ nullptr };
    void            operator()( SDL_GPUGraphicsPipeline * pipeline ) const noexcept;
  };

  /// Releases a buffer of the device it holds.
  struct BufferDeleter {
    SDL_GPUDevice * device{ nullptr };
    void            operator()( SDL_GPUBuffer * buffer ) const noexcept;
  };

  /// Releases a transfer buffer of the device it holds.
  struct TransferBufferDeleter {
    SDL_GPUDevice * device{ nullptr };
    void            operator()( SDL_GPUTransferBuffer * buffer ) const noexcept;
  };

  /// Submits a command buffer that was never submitted, so an abandoned frame still gives back its swapchain textures.
  struct CommandBufferSubmitter {
    void operator()( SDL_GPUCommandBuffer * commandBuffer ) const noexcept;
  };

  /// Releases a texture of the device it holds.
  struct TextureDeleter {
    SDL_GPUDevice * device{ nullptr };
    void            operator()( SDL_GPUTexture * texture ) const noexcept;
  };

  using Device         = std::unique_ptr<SDL_GPUDevice, DeviceDeleter>;
  using Shader         = std::unique_ptr<SDL_GPUShader, ShaderDeleter>;
  using Pipeline       = std::unique_ptr<SDL_GPUGraphicsPipeline, PipelineDeleter>;
  using Buffer         = std::unique_ptr<SDL_GPUBuffer, BufferDeleter>;
  using TransferBuffer = std::unique_ptr<SDL_GPUTransferBuffer, TransferBufferDeleter>;
  using CommandBuffer  = std::unique_ptr<SDL_GPUCommandBuffer, CommandBufferSubmitter>;
  using Texture        = std::unique_ptr<SDL_GPUTexture, TextureDeleter>;

  /// How many pipelines a format has: opaque or translucent, each unmirrored or mirrored.
  static constexpr size_t PIPELINES_PER_FORMAT = 4;

  /// The pipelines for one target texture format (an SDL_GPUTextureFormat), by PipelineIndex(): opaque or translucent,
  /// and unmirrored (front faces wind counter-clockwise) or mirrored (front faces wind clockwise).
  struct FormatPipeline {
    uint32_t                                   format{ 0 };
    std::array<Pipeline, PIPELINES_PER_FORMAT> pipelines;
  };

  /// The textures a render target is drawn through: a multisampled colour texture that is resolved into it (null
  /// without multisampling, when the target is drawn into directly) and a depth texture, both of one pixel size.
  struct TargetTextures {
    Texture                 colour;
    Texture                 depth;
    std::array<uint32_t, 2> size{};
  };

  /// Where Draw() draws.
  struct DrawTarget {
    SDL_GPUTexture *     colour{ nullptr };   ///< Drawn into: the multisampled texture, or the target itself without MSAA.
    SDL_GPUTexture *     resolve{ nullptr };  ///< The target colour is resolved into, or null without MSAA.
    SDL_GPUTexture *     depth{ nullptr };    ///< Cleared first, and tested against.
    size_t               pipeline{ 0 };       ///< Index in pipelines_ of the pipelines for the target's format.
    std::array<float, 2> size{};              ///< In the coordinates View2D::zoom is measured in.
    bool                 clear{ true };       ///< Whether to clear the colour first.
    bool                 keepSamples{ true }; ///< Whether to keep the multisampled colour for a later Draw() to load.
  };

  /// Where a live mesh's geometry is in the shared streams. Every vertex stream holds a mesh's vertices at the same
  /// place, so one first vertex serves them all.
  struct MeshRange {
    gfx::MeshID id{ 0 }; ///< 0 if the slot holds no mesh.
    uint32_t    firstVertex{ 0 };
    uint32_t    vertexCount{ 0 };
    uint32_t    firstIndex{ 0 };
    uint32_t    indexCount{ 0 };
  };

  /// One stream of shared geometry: the CPU copy, and the GPU buffer whose first `uploaded` elements match it.
  template <class T>
  struct GeometryStream {
    std::vector<T> data;
    Buffer         buffer;
    size_t         capacity{ 0 }; ///< Elements the buffer holds.
    size_t         uploaded{ 0 };
  };

  /// The draw parameters SDL_GPUIndexedIndirectDrawCommand holds, laid out the same.
  struct DrawCommand {
    uint32_t indexCount{ 0 };
    uint32_t instanceCount{ 0 };
    uint32_t firstIndex{ 0 };
    int32_t  vertexOffset{ 0 };
    uint32_t firstInstance{ 0 };
  };

  /// Consecutive draw commands drawn with one pipeline: one indirect draw.
  struct DrawBatch {
    uint32_t firstCommand{ 0 };
    uint32_t commandCount{ 0 };
    bool     translucent{ false };
    bool     mirrored{ false };
  };

public:
  /// An ANTIALIASING choice: its saved key, display text and samples per pixel.
  struct AntialiasingChoice {
    std::string_view key;
    std::string_view label;
    uint32_t         samples{ 1 };
  };

  /// Every ANTIALIASING choice a GPU may offer, fewest samples first; GetOptions() offers those the GPU can do. Off
  /// (one sample) is first and always offered.
  static constexpr std::array<AntialiasingChoice, 4> ANTIALIASING_CHOICES{ {
    { .key = "off", .label = "Off", .samples = 1 },
    { .key = "msaa2", .label = "MSAA 2x", .samples = 2 },
    { .key = "msaa4", .label = "MSAA 4x", .samples = 4 },
    { .key = "msaa8", .label = "MSAA 8x", .samples = 8 },
  } };

  /// The bits of depth every depth format drawn with has at least: D24_UNORM's.
  static constexpr unsigned DEPTH_BITS = 24;

  /// The most instances one Render() or RenderToImage() can draw: past it, D24_UNORM would not keep their depths apart.
  static constexpr size_t MAX_INSTANCES_PER_RENDER = ( size_t{ 1 } << ( DEPTH_BITS - 1 ) ) - 1;

  /// The backend's ID, which names its config file (see GraphicsConfigName()).
  static constexpr std::string_view BACKEND_ID = "sdl_gpu";

  /// The options' saved keys, and the labels menus show.
  static constexpr std::string_view ANTIALIASING_KEY   = "antialiasing";
  static constexpr std::string_view ANTIALIASING_LABEL = "Display.Antialiasing";
  static constexpr std::string_view VSYNC_KEY          = "vsync";
  static constexpr std::string_view VSYNC_LABEL        = "Display.Vertical Sync";

  /// The options' IDs.
  static constexpr OptionID ANTIALIASING = 0; ///< A choice among "off", "msaa2", "msaa4" and "msaa8", those the GPU can do.
  static constexpr OptionID VSYNC        = 1; ///< A bool.

private:
  SDLWindowManager &       windows_;
  ConfigHandler            config_;         ///< Cold.
  std::vector<std::string> configMessages_; ///< Cold: what loading skipped, until taken.
  /// Declared before every resource, so it is destroyed after them.
  Device                               device_;
  Shader                               vertexShader_;
  Shader                               fragmentShader_;
  std::optional<uint32_t>              depthFormat_;      ///< An SDL_GPUTextureFormat, picked by the constructor.
  uint32_t                             sampleCount_{ 1 }; ///< Samples per pixel in use: 1, 2, 4 or 8.
  bool                                 vsync_{ true };    ///< Whether windows present with vsync, as in use.
  OptionSet                            options_;
  std::vector<uint32_t>                antialiasingSamples_;     ///< Samples per pixel of each ANTIALIASING choice.
  bool                                 optionsChanged_{ false }; ///< Whether options_ has changes not yet in use.
  std::vector<FormatPipeline>          pipelines_;
  std::vector<MeshRange>               meshes_; ///< By MeshID index.
  GeometryStream<std::array<float, 2>> positions_;
  GeometryStream<uint32_t>             indices_;
  size_t                               deadVertices_{ 0 }; ///< Stream elements of destroyed meshes, not yet compacted.
  size_t                               deadIndices_{ 0 };
  Buffer                               instanceBuffer_;
  size_t                               instanceCapacity_{ 0 };
  Buffer                               indirectBuffer_;
  size_t                               indirectCapacity_{ 0 }; ///< Draw commands indirectBuffer_ holds.
  TransferBuffer                       uploadBuffer_;
  size_t                               uploadCapacity_{ 0 }; ///< Bytes.
  std::vector<DrawCommand>             commands_;            ///< The current Draw()'s; kept for their capacity.
  std::vector<DrawBatch>               batches_;
  std::vector<uint32_t>                bucketStarts_;     ///< By BucketOf(): where the next opaque instance of each goes.
  uint32_t                             opaqueCount_{ 0 }; ///< The current Draw()'s opaque instances.
  std::vector<SDLGPURenderTarget2D *>  targets_;          ///< The live render targets, not owned.
  CommandBuffer                        commandBuffer_;    ///< The current frame's; null between frames.

public:
  /// Registers the components with the registry (see RenderSystem2D), registers the backend's config file with the
  /// config manager, creates the GPU device, with whichever SDL_GPU driver SDL picks for the shipped shader formats
  /// (SDL_HINT_GPU_DRIVER chooses one), picks the depth format, describes the options the GPU supports, sets them to
  /// their defaults and then to the saved choices (never failing on the file's contents), and starts observing the
  /// window manager. The manager's video subsystem must be up, as it is while the manager lives. Fails with SDL's error
  /// if no device can be created, if the GPU has neither D32_FLOAT nor D24_UNORM depth, or if another render system of
  /// this backend uses the config manager. The registry, window manager and config manager must outlive the render
  /// system.
  explicit SDLGPURenderSystem2D( EntityRegistry & registry, SDLWindowManager & windows, ConfigManager & config );

  SDLGPURenderSystem2D( const SDLGPURenderSystem2D & )             = delete;
  SDLGPURenderSystem2D & operator=( const SDLGPURenderSystem2D & ) = delete;

  /// Destroys the targets and meshes (see RenderSystem2D::ReleaseResources()), submits any unfinished frame, waits for the
  /// GPU, and stops observing the manager.
  ~SDLGPURenderSystem2D() override;

  /// Returns BACKEND_ID.
  [[nodiscard]] std::string_view BackendID() const noexcept override;

  /// Returns the options the GPU supports, described in the class comment; their IDs are ANTIALIASING and VSYNC.
  [[nodiscard]] Options & GetOptions() override;

  /// Writes the options that differ from their defaults to the config file, in ID order, replacing it. Returns why if
  /// the storage could not write.
  [[nodiscard]] std::expected<void, std::string> SaveConfig() override;

  /// Resets every option to its default, putting it into use as Set() does, and removes the config file. Returns why if
  /// the storage could not remove it; the options are reset regardless.
  [[nodiscard]] std::expected<void, std::string> RestoreDefaults() override;

  /// Returns the name of the SDL_GPU driver in use, such as "vulkan" or "direct3d12".
  [[nodiscard]] const char * DriverName() const;

  /// Returns how many render targets are alive.
  [[nodiscard]] size_t TargetCount() const noexcept;

  /// Returns the samples per pixel in use: ANTIALIASING's, once it has taken effect.
  [[nodiscard]] uint32_t SampleCount() const noexcept;

  /// Returns the depth of a Render()'s instance at the index, as written to the depth buffer: 1 - ( index + 1 ) /
  /// 2^DEPTH_BITS. Exact in a float, below the clear depth of 1 and decreasing, so later instances are on top.
  [[nodiscard]] static float InstanceDepth( size_t index ) noexcept;

  /// Returns how many vertices the shared streams hold, destroyed meshes' not yet compacted away included.
  [[nodiscard]] size_t StoredVertexCount() const noexcept;

  /// Draws the instances through the view into a new offscreen image of the given pixel size (the coordinates
  /// View2D::zoom is measured in), the way Render() draws into a window, waits for the GPU and returns the image as RGBA8
  /// rows, top row first. For tests and screenshots. Fails during a frame, if the size is not positive, an instance's
  /// mesh does not exist, there are more than MAX_INSTANCES_PER_RENDER instances or SDL fails.
  [[nodiscard]] std::vector<uint8_t> RenderToImage( std::array<int32_t, 2> size, const gfx::View2D & view, std::span<const gfx::MeshInstance> instances );

  /// Returns how many indirect draws the latest Render() or RenderToImage() issued, for tests: 0 with no instances and,
  /// with none mirrored, 1 per pass (opaque, translucent) that has instances.
  [[nodiscard]] size_t LastDrawCount() const noexcept;

  /// Returns how many draw commands the latest Render() or RenderToImage() issued, for tests: one per (mesh, mirroring)
  /// pair among the opaque instances, plus one per run of translucent ones sharing a mesh and mirroring.
  [[nodiscard]] size_t LastCommandCount() const noexcept;

protected:
  /// Returns the messages about what loading the saved options skipped since the last call, and forgets them.
  [[nodiscard]] std::vector<std::string> TakeBackendConfigMessages() override;

  /// Copies the mesh into the shared streams; it is uploaded before the next draw. Fails if the ID is 0 or its slot is
  /// taken, the geometry is invalid, or the streams would outgrow what SDL can address.
  void UploadMesh( gfx::MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) override;

  /// Frees the mesh's slot, compacting the streams once destroyed meshes outweigh live ones. Fails if no mesh has the ID.
  void DiscardMesh( gfx::MeshID mesh ) override;

  /// Starts a frame's command buffer. Fails if a frame is already started or SDL fails.
  void BeginFrame() override;

  /// Makes the target for the window; it claims the window for the GPU when first rendered. Fails if the window is not
  /// open.
  [[nodiscard]] std::unique_ptr<gfx::RenderTarget2D> CreateWindowTarget( WindowID window ) override;

  /// Submits the frame, presenting every target rendered in it, then puts options changed during the frame into use.
  /// Fails if no frame is started or SDL fails.
  void EndFrame() override;

private:
  /// Returns every option's descriptor, by ID.
  [[nodiscard]] std::span<const OptionDescriptor> Descriptors() const override;

  /// Returns the option's value, which may not have taken effect yet. Fails if no option has the ID.
  [[nodiscard]] OptionValue Get( OptionID option ) const override;

  /// Sets the option, putting it into use at once outside a frame and after EndFrame() during one. Fails if no option
  /// has the ID or the value is invalid, such as a sample count the GPU cannot do.
  void Set( OptionID option, const OptionValue & value ) override;

  /// Puts the options' values into use: drops the pipelines and targets' textures if the sample count changed, and sets
  /// every claimed target's present mode if vsync changed.
  void ApplyOptions();

  /// Fails if the window still has a render target: closing it first is a bug, since the target would go on to use a
  /// destroyed window.
  void OnWindowClosing( WindowID window, SDL_Window * native ) override;

  /// Returns the index in pipelines_ of the pipelines for a target format, creating them if new. Fails if the format
  /// cannot be multisampled at the device's sample count, or SDL fails.
  [[nodiscard]] size_t PipelineFor( uint32_t format );

  /// Makes the targets' textures for a colour format (an SDL_GPUTextureFormat) and pixel size, unless they already have
  /// that size. Fails if SDL fails.
  void ReserveTargets( TargetTextures & targets, uint32_t format, std::array<uint32_t, 2> size );

  /// Returns the opaque instance's slot in bucketStarts_: unmirrored instances by mesh slot, then mirrored ones.
  [[nodiscard]] size_t BucketOf( const gfx::MeshInstance & instance ) const noexcept;

  /// Appends a draw command for instances of the mesh, starting a new batch unless the last one has the same pipeline.
  void AddCommand( const MeshRange & range, uint32_t instanceCount, uint32_t firstInstance, bool translucent, bool mirrored );

  /// Returns a live mesh's range. Fails if no mesh has the ID.
  [[nodiscard]] const MeshRange & RangeOf( gfx::MeshID mesh ) const;

  /// Fails if the mesh does not exist.
  void CheckMesh( gfx::MeshID mesh ) const;

  /// Packs every live mesh's geometry to the front of the streams, which are then uploaded whole before the next draw.
  void Compact();

  /// Fills commands_, batches_, bucketStarts_ and opaqueCount_ for the instances: the opaque ones' commands by
  /// mirroring and mesh, then the translucent ones' in order. Fails if an instance's mesh does not exist or there are too many.
  void BuildCommands( std::span<const gfx::MeshInstance> instances );

  /// Writes the instances in the GPU layout, with their depths, where BuildCommands() placed them: the opaque ones by
  /// bucket, front to back within each, then the translucent ones in order. Uses up bucketStarts_.
  void WriteInstances( std::byte * destination, std::span<const gfx::MeshInstance> instances );

  /// Makes the buffer hold at least count elements of elementSize bytes, replacing it (contents lost) if it is too
  /// small. Returns whether it was replaced. Fails if SDL fails or the buffer would pass SDL's 4 GiB limit.
  bool Reserve( Buffer & buffer, size_t & capacity, size_t count, size_t elementSize, uint32_t usage );

  /// Makes the upload transfer buffer hold at least the given bytes. Fails if SDL fails or it would pass 4 GiB.
  void ReserveUpload( size_t bytes );

  /// Records the uploads of new geometry, the instances and their draw commands, and a render pass drawing them into
  /// the target. Fails if an instance's mesh does not exist, there are too many instances or SDL fails.
  void Draw( SDL_GPUCommandBuffer * commandBuffer, const DrawTarget & target, const gfx::View2D & view, std::span<const gfx::MeshInstance> instances );
};

/// The RenderTarget2D of one window, made by SDLGPURenderSystem2D::CreateWindowTarget(): the window's swapchain claim,
/// its colour and depth textures and its swapchain texture for the current frame. Holds the SDL_Window and the render
/// system, so Render() looks nothing up. Destroying it releases the window's claim. Must be destroyed before the render
/// system and before its window is closed.
class SDLGPURenderTarget2D final : public gfx::RenderTarget2D {
private:
  friend class SDLGPURenderSystem2D;

private:
  SDLGPURenderSystem2D & system_;
  WindowID               window_{ NO_WINDOW };
  SDL_Window *           native_{ nullptr };
  bool                   claimed_{ false }; ///< Whether the window is claimed for the GPU: lazily, when first drawn.
  /// Index into the render system's pipelines for the swapchain's format, found once SDL has made the swapchain: a window
  /// claimed while minimised may have none yet.
  std::optional<size_t>                pipeline_;
  SDLGPURenderSystem2D::TargetTextures textures_;           ///< Made the first time the window is drawn, then kept.
  uint32_t                             presentMode_{ 0 };   ///< The SDL_GPUPresentMode its swapchain uses; SDL starts with vsync.
  SDL_GPUTexture *                     texture_{ nullptr }; ///< Borrowed from SDL until the frame is submitted; null if none this frame.
  bool                                 acquired_{ false };  ///< Whether the texture was asked for this frame (it may still be null).
  bool                                 cleared_{ false };   ///< Whether a Render() this frame has cleared it.

public:
  /// Registers with the render system. Made by it, for the open window with this SDL_Window.
  explicit SDLGPURenderTarget2D( SDLGPURenderSystem2D & system, WindowID window, SDL_Window * native );

  SDLGPURenderTarget2D( const SDLGPURenderTarget2D & )             = delete;
  SDLGPURenderTarget2D & operator=( const SDLGPURenderTarget2D & ) = delete;

  /// Releases the window's claim, if it has one, and unregisters from the render system.
  ~SDLGPURenderTarget2D() override;

  /// Claims the window if new, takes its swapchain texture if this is its first Render() this frame, and draws the
  /// instances through the view, clearing first if this is its first Render() this frame. Does nothing if the window
  /// has no swapchain texture (minimised or zero-size). Fails if no frame is started, an instance's mesh does not exist or
  /// SDL fails.
  void Render( const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) override;

  /// Returns whether the window is claimed for the GPU, which happens when it is first rendered with an area.
  [[nodiscard]] bool IsClaimed() const noexcept;

  /// Returns whether the window's swapchain presents with vsync, or nothing if the window is not claimed. With VSYNC
  /// off it still does if the swapchain supports neither mailbox nor immediate presentation.
  [[nodiscard]] std::optional<bool> WaitsForVsync() const;

  /// Returns the pixel size of the colour and depth textures, or nothing if it has none (it has not been drawn, or the
  /// window is not claimed).
  [[nodiscard]] std::optional<std::array<uint32_t, 2>> TextureSize() const;

private:
  /// Claims the window if it is not yet, returning whether it is: false while it is minimised or has no area.
  [[nodiscard]] bool Claim();

  /// Sets the window's present mode to what the device's vsync asks for, as near as its swapchain allows. Logs a
  /// warning and keeps the present mode if SDL refuses.
  void ApplyPresentMode();
};

/// Makes an SDLGPURenderSystem2D, for RenderSystem2DChoice.
[[nodiscard]] std::unique_ptr<gfx::RenderSystem2D> MakeSDLGPURenderSystem2D( EntityRegistry & registry, SDLWindowManager & windows, ConfigManager & config );

/// The SDL_GPU render system as a choice for FindRenderSystem2D(), saved under its backend ID, "sdl_gpu".
inline constexpr gfx::RenderSystem2DChoice<SDLWindowManager> SDL_GPU_RENDER_SYSTEM_2D{ .name = SDLGPURenderSystem2D::BACKEND_ID, .create = &MakeSDLGPURenderSystem2D };

}
