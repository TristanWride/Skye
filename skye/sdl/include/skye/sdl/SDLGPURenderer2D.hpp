#pragma once

#include "skye/WindowID.hpp"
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
// DXIL shaders, so Direct3D 12 and Vulkan. Each frame is one command buffer. Each Render() uploads its quads to a GPU
// storage buffer (through a transfer buffer; both grow as needed and are kept) and draws them with one instanced draw:
// six vertices per quad, built by the vertex shader from the storage buffer, with the view pushed as uniforms.
//
// Windows are claimed for the GPU lazily, the first time they are rendered, with SDL's default present mode (vsync),
// so rendering paces the app loop to the display. A window that is minimised or has no area gets no swapchain
// texture (or is not claimed until it has one), and rendering into it does nothing. The renderer observes the window manager, so it releases a window's
// claim before the window is destroyed; it also releases every claim when it is destroyed.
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

  // The pipeline for one target texture format (an SDL_GPUTextureFormat).
  struct FormatPipeline {
    uint32_t format = 0;
    Pipeline pipeline;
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

private:
  window::SDLWindowManager & windows_;
  // Declared before every resource, so it is destroyed after them.
  Device                      device_;
  Shader                      vertexShader_;
  Shader                      fragmentShader_;
  std::vector<FormatPipeline> pipelines_;
  Buffer                      quadBuffer_;
  TransferBuffer              uploadBuffer_;
  size_t                      quadCapacity_{ 0 }; // Quads quadBuffer_ and uploadBuffer_ hold.
  std::vector<Claim>          claims_;
  CommandBuffer               commandBuffer_; // The current frame's; null between frames.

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

  // Starts a frame's command buffer. Fails if a frame is already started or SDL fails.
  void BeginFrame() override;

  // Claims the window if new, takes its swapchain texture if this is its first Render() this frame, and draws the quads
  // through the view, clearing first if this is its first Render() this frame. Does nothing if the window has no
  // swapchain texture (minimised or zero-size). Fails if no frame is started, the window is not open or SDL fails.
  void Render( WindowID window, const View2D & view, std::span<const QuadInstance> quads ) override;

  // Submits the frame, presenting every window rendered in it. Fails if no frame is started or SDL fails.
  void EndFrame() override;

  // Draws the quads through the view into a new offscreen image of the given pixel size (the coordinates View2D::zoom
  // is measured in), waits for the GPU and returns the image as RGBA8 rows, top row first. For tests and screenshots.
  // Fails during a frame, if the size is not positive or if SDL fails.
  [[nodiscard]] std::vector<uint8_t> RenderToImage( std::array<int32_t, 2> size, const View2D & view, std::span<const QuadInstance> quads );

private:
  // Releases the window's claim before the window manager destroys it. Fails during a frame in which the window was
  // rendered.
  void OnWindowClosing( WindowID window, SDL_Window * native ) override;

  // Returns the window's claim, claiming the window first if new, or null if it is new and cannot be claimed yet
  // (minimised or with no area). Fails if the window is not open or SDL fails.
  [[nodiscard]] Claim * ClaimOf( WindowID window );

  // Returns the index in pipelines_ of the pipeline for a target format, creating it if new. Fails if SDL fails.
  [[nodiscard]] size_t PipelineFor( uint32_t format );

  // Makes the quad and upload buffers hold at least count quads. Fails if SDL fails.
  void Reserve( size_t count );

  // Records the quads' upload into quadBuffer_ and a render pass drawing them into the target. Fails if SDL fails.
  void Draw( SDL_GPUCommandBuffer * commandBuffer, const Target & target, const View2D & view, std::span<const QuadInstance> quads );
};

}
