#pragma once

#include "skye/WindowID.hpp"
#include "skye/gfx/Renderer2D.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace skye::testing {

// Renderer2D that draws nothing and records what it was asked to draw, frame by frame, for tests of code that renders
// (such as gfx::RenderSystem). It knows no windows, so it accepts any window ID; it still fails, as a real backend
// does, on Render() or EndFrame() outside a frame and on BeginFrame() inside one.
class MockRenderer2D final : public gfx::Renderer2D {
public:
  // One Render() call.
  struct RenderCall {
    WindowID                       window = 0;
    gfx::View2D                    view;
    std::vector<gfx::QuadInstance> quads;          // A copy of the span's contents.
    const gfx::QuadInstance *      data = nullptr; // The span's data pointer, to check where the caller kept them.
  };

private:
  std::vector<std::vector<RenderCall>> frames_; // Ended frames, then the current one while inFrame_.
  bool                                 inFrame_{ false };

public:
  // Starts with no frames recorded.
  explicit MockRenderer2D() = default;

  MockRenderer2D( const MockRenderer2D & )             = delete;
  MockRenderer2D & operator=( const MockRenderer2D & ) = delete;

  // Starts recording a frame. Fails if a frame is already started.
  void BeginFrame() override;

  // Records the call. Fails if no frame is started.
  void Render( WindowID window, const gfx::View2D & view, std::span<const gfx::QuadInstance> quads ) override;

  // Ends the frame. Fails if no frame is started.
  void EndFrame() override;

  // Returns whether a frame is started and not yet ended.
  [[nodiscard]] bool InFrame() const noexcept;

  // Returns how many frames have ended.
  [[nodiscard]] size_t FrameCount() const noexcept;

  // Returns the Render() calls of an ended frame, oldest frame 0. Fails if there is no such frame.
  [[nodiscard]] std::span<const RenderCall> Frame( size_t frame ) const;

  // Returns the Render() calls of the latest ended frame. Fails if no frame has ended.
  [[nodiscard]] std::span<const RenderCall> LastFrame() const;
};

}
