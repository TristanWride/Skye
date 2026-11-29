#pragma once

#include "skye/WindowID.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/Renderer2D.hpp"
#include "skye/sdl/SDLWindowManager.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// Forward-declared so this header does not pull in SDL.
struct SDL_GPUBuffer;
struct SDL_GPUCommandBuffer;
struct SDL_GPUDevice;
struct SDL_GPUGraphicsPipeline;
struct SDL_GPUShader;
struct SDL_GPUTexture;
struct SDL_GPUTransferBuffer;
struct SDL_Window;

namespace skye::gfx {

// Renderer2D backed by SDL 3's GPU API (SDL_GPU), which runs on Direct3D 12, Vulkan or Metal; it ships SPIR-V and
// DXIL shaders, so Direct3D 12 and Vulkan.
//
// Meshes share GPU buffers: one vertex buffer per vertex attribute stream (today only positions) and one index buffer,
// each mesh recording where its vertices and indices start. A CPU copy of the streams is kept; new meshes are appended
// and uploaded before the next draw that needs them. Destroyed meshes leave holes until the holes outgrow the live
// geometry, when the copy is compacted and uploaded whole, so memory stays within about twice the live geometry plus
// the GPU buffers' power-of-two rounding. The buffers grow as needed and are kept.
//
// Each frame is one command buffer. Each Render() uploads its instances to a per-instance vertex buffer and one
// indexed indirect draw command per run of consecutive instances sharing a mesh and mirroring to an indirect buffer,
// then draws them with SDL_DrawGPUIndexedPrimitivesIndirect(): once if no instance is mirrored, otherwise once per run
// of consecutive commands that share a mirroring, since mirrored instances need a pipeline with the opposite front
// face. Instance data is read through the input assembler (instance-rate vertex attributes), which honours each
// command's first instance on Direct3D 12 and Vulkan alike; SV_InstanceID would not, as Direct3D 12 does not add it.
//
// Windows are claimed for the GPU lazily, the first time they are rendered, with SDL's default present mode (vsync),
// so rendering paces the app loop to the display. A window that is minimised or has no area gets no swapchain
// texture (or is not claimed until it has one), and rendering into it does nothing. The renderer observes the window
// manager, so it releases a window's claim before the window is destroyed; it also releases every claim when it is
// destroyed.
// The window manager must outlive the renderer. Windows must not be closed during a frame (between BeginFrame() and
// EndFrame()).
// Not thread-safe: SDL requires every call on the main thread.
class SDLGPURenderer2D final : public Renderer2D, private window::SDLWindowObserver {
private:
  // Destroys the GPU device.
  struct DeviceDeleter {
    void operator()( SDL_GPUDevice * device ) const noexcept;
  };

  // Releases a GPU resource of the device it holds. Defined where SDL is included.
  struct ShaderDeleter {
    SDL_GPUDevice * device = nullptr;
    void            operator()( SDL_GPUShader * shader ) const noexcept;
  };

  struct PipelineDeleter {
    SDL_GPUDevice * device = nullptr;
    void            operator()( SDL_GPUGraphicsPipeline * pipeline ) const noexcept;
  };

  struct BufferDeleter {
    SDL_GPUDevice * device = nullptr;
    void            operator()( SDL_GPUBuffer * buffer ) const noexcept;
  };

  struct TransferBufferDeleter {
    SDL_GPUDevice * device = nullptr;
    void            operator()( SDL_GPUTransferBuffer * buffer ) const noexcept;
  };

  // Submits a command buffer that was never submitted, so an abandoned frame still gives back its swapchain textures.
  struct CommandBufferSubmitter {
    void operator()( SDL_GPUCommandBuffer * commandBuffer ) const noexcept;
  };

  using Device         = std::unique_ptr<SDL_GPUDevice, DeviceDeleter>;
  using Shader         = std::unique_ptr<SDL_GPUShader, ShaderDeleter>;
  using Pipeline       = std::unique_ptr<SDL_GPUGraphicsPipeline, PipelineDeleter>;
  using Buffer         = std::unique_ptr<SDL_GPUBuffer, BufferDeleter>;
  using TransferBuffer = std::unique_ptr<SDL_GPUTransferBuffer, TransferBufferDeleter>;
  using CommandBuffer  = std::unique_ptr<SDL_GPUCommandBuffer, CommandBufferSubmitter>;

  // The pipelines for one target texture format (an SDL_GPUTextureFormat): one for unmirrored instances, whose front
  // faces wind counter-clockwise, and one for mirrored ones, whose front faces wind clockwise.
  struct FormatPipeline {
    uint32_t format = 0;
    Pipeline unmirrored;
    Pipeline mirrored;
  };

  // A window claimed for the GPU, and its swapchain texture for the current frame.
  struct Claim {
    WindowID     window = 0;
    SDL_Window * native = nullptr;
    // Index into pipelines_ for the swapchain's format, found once SDL has made the swapchain: a window claimed while
    // minimised may have none yet.
    std::optional<size_t> pipeline;
    SDL_GPUTexture *      texture  = nullptr; // Borrowed from SDL until the frame is submitted; null if none this frame.
    bool                  acquired = false;   // Whether the texture was asked for this frame (it may still be null).
    bool                  cleared  = false;   // Whether a Render() this frame has cleared it.
  };

  // Where Draw() draws.
  struct Target {
    SDL_GPUTexture *     texture  = nullptr;
    size_t               pipeline = 0;
    std::array<float, 2> size{}; // In the coordinates View2D::zoom is measured in.
    bool                 clear = true;
  };

  // Where a live mesh's geometry is in the shared streams. Every vertex stream holds a mesh's vertices at the same
  // place, so one first vertex serves them all.
  struct MeshRange {
    MeshID   id          = 0; // 0 if the slot holds no mesh.
    uint32_t firstVertex = 0;
    uint32_t vertexCount = 0;
    uint32_t firstIndex  = 0;
    uint32_t indexCount  = 0;
  };

  // One stream of shared geometry: the CPU copy, and the GPU buffer whose first `uploaded` elements match it.
  template <class T>
  struct GeometryStream {
    std::vector<T> data;
    Buffer         buffer;
    size_t         capacity = 0; // Elements the buffer holds.
    size_t         uploaded = 0;
  };

  // The draw parameters SDL_GPUIndexedIndirectDrawCommand holds, laid out the same.
  struct DrawCommand {
    uint32_t indexCount    = 0;
    uint32_t instanceCount = 0;
    uint32_t firstIndex    = 0;
    int32_t  vertexOffset  = 0;
    uint32_t firstInstance = 0;
  };

  // Consecutive draw commands drawn with one pipeline: one indirect draw.
  struct DrawBatch {
    uint32_t firstCommand = 0;
    uint32_t commandCount = 0;
    bool     mirrored     = false;
  };

private:
  window::SDLWindowManager & windows_;
  // Declared before every resource, so it is destroyed after them.
  Device                               device_;
  Shader                               vertexShader_;
  Shader                               fragmentShader_;
  std::vector<FormatPipeline>          pipelines_;
  std::vector<MeshRange>               meshes_; // By MeshID index.
  GeometryStream<std::array<float, 2>> positions_;
  GeometryStream<uint32_t>             indices_;
  size_t                               deadVertices_{ 0 }; // Stream elements of destroyed meshes, not yet compacted.
  size_t                               deadIndices_{ 0 };
  Buffer                               instanceBuffer_;
  size_t                               instanceCapacity_{ 0 };
  Buffer                               indirectBuffer_;
  size_t                               indirectCapacity_{ 0 }; // Draw commands indirectBuffer_ holds.
  TransferBuffer                       uploadBuffer_;
  size_t                               uploadCapacity_{ 0 }; // Bytes.
  std::vector<DrawCommand>             commands_;            // The current Draw()'s; kept for their capacity.
  std::vector<DrawBatch>               batches_;
  std::vector<Claim>                   claims_;
  CommandBuffer                        commandBuffer_; // The current frame's; null between frames.

public:
  // Creates the GPU device, with whichever SDL_GPU driver SDL picks for the shipped shader formats (SDL_HINT_GPU_DRIVER
  // chooses one), and starts observing the window manager. The manager's video subsystem must be up, as it is while the
  // manager lives. Fails with SDL's error if no device can be created.
  explicit SDLGPURenderer2D( window::SDLWindowManager & windows );

  SDLGPURenderer2D( const SDLGPURenderer2D & )             = delete;
  SDLGPURenderer2D & operator=( const SDLGPURenderer2D & ) = delete;

  // Submits any unfinished frame, waits for the GPU, releases every claimed window and stops observing the manager.
  ~SDLGPURenderer2D() override;

  // Returns the name of the SDL_GPU driver in use, such as "vulkan" or "direct3d12".
  [[nodiscard]] const char * DriverName() const;

  // Returns how many windows are claimed for the GPU.
  [[nodiscard]] size_t ClaimedWindowCount() const noexcept;

  // Returns how many vertices the shared streams hold, destroyed meshes' not yet compacted away included.
  [[nodiscard]] size_t StoredVertexCount() const noexcept;

  // Copies the mesh into the shared streams; it is uploaded before the next draw. Fails if the ID is 0 or its slot is
  // taken, the geometry is invalid, or the streams would outgrow what SDL can address.
  void CreateMesh( MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) override;

  // Frees the mesh's slot, compacting the streams once destroyed meshes outweigh live ones. Fails if no mesh has the ID.
  void DestroyMesh( MeshID mesh ) override;

  // Starts a frame's command buffer. Fails if a frame is already started or SDL fails.
  void BeginFrame() override;

  // Claims the window if new, takes its swapchain texture if this is its first Render() this frame, and draws the
  // instances through the view, clearing first if this is its first Render() this frame. Does nothing if the window has
  // no swapchain texture (minimised or zero-size). Fails if no frame is started, the window is not open, an instance's
  // mesh does not exist or SDL fails.
  void Render( WindowID window, const View2D & view, std::span<const MeshInstance> instances ) override;

  // Submits the frame, presenting every window rendered in it. Fails if no frame is started or SDL fails.
  void EndFrame() override;

  // Draws the instances through the view into a new offscreen image of the given pixel size (the coordinates
  // View2D::zoom is measured in), waits for the GPU and returns the image as RGBA8 rows, top row first. For tests and
  // screenshots. Fails during a frame, if the size is not positive, an instance's mesh does not exist or SDL fails.
  [[nodiscard]] std::vector<uint8_t> RenderToImage( std::array<int32_t, 2> size, const View2D & view, std::span<const MeshInstance> instances );

  // Returns how many indirect draws the latest Render() or RenderToImage() issued, for tests: 0 with no instances, 1
  // if none is mirrored.
  [[nodiscard]] size_t LastDrawCount() const noexcept;

private:
  // Releases the window's claim before the window manager destroys it. Fails during a frame in which the window was
  // rendered.
  void OnWindowClosing( WindowID window, SDL_Window * native ) override;

  // Returns the window's claim, claiming the window first if new, or null if it is new and cannot be claimed yet
  // (minimised or with no area). Fails if the window is not open or SDL fails.
  [[nodiscard]] Claim * ClaimOf( WindowID window );

  // Returns the index in pipelines_ of the pipelines for a target format, creating them if new. Fails if SDL fails.
  [[nodiscard]] size_t PipelineFor( uint32_t format );

  // Returns a live mesh's range. Fails if no mesh has the ID.
  [[nodiscard]] const MeshRange & RangeOf( MeshID mesh ) const;

  // Packs every live mesh's geometry to the front of the streams, which are then uploaded whole before the next draw.
  void Compact();

  // Fills commands_ and batches_ for the instances, in order. Fails if an instance's mesh does not exist.
  void BuildCommands( std::span<const MeshInstance> instances );

  // Makes the buffer hold at least count elements of elementSize bytes, replacing it (contents lost) if it is too
  // small. Returns whether it was replaced. Fails if SDL fails or the buffer would pass SDL's 4 GiB limit.
  bool Reserve( Buffer & buffer, size_t & capacity, size_t count, size_t elementSize, uint32_t usage );

  // Makes the upload transfer buffer hold at least the given bytes. Fails if SDL fails or it would pass 4 GiB.
  void ReserveUpload( size_t bytes );

  // Records the uploads of new geometry, the instances and their draw commands, and a render pass drawing them into
  // the target. Fails if an instance's mesh does not exist or SDL fails.
  void Draw( SDL_GPUCommandBuffer * commandBuffer, const Target & target, const View2D & view, std::span<const MeshInstance> instances );
};

}
