#include "skye/testing/MockRenderer2D.hpp"

#include "skye/Util.hpp"

namespace skye::testing {

void MockRenderer2D::BeginFrame() {
  if ( inFrame_ ) util::Fail( "BeginFrame() was called during a frame." );

  frames_.emplace_back();
  inFrame_ = true;
}

void MockRenderer2D::Render( WindowID window, const gfx::View2D & view, std::span<const gfx::QuadInstance> quads ) {
  if ( !inFrame_ ) util::Fail( "Render() was called outside a frame." );

  frames_.back().push_back( RenderCall{ .window = window, .view = view, .quads = { quads.begin(), quads.end() }, .data = quads.data() } );
}

void MockRenderer2D::EndFrame() {
  if ( !inFrame_ ) util::Fail( "EndFrame() was called outside a frame." );

  inFrame_ = false;
}

bool MockRenderer2D::InFrame() const noexcept {
  return inFrame_;
}

size_t MockRenderer2D::FrameCount() const noexcept {
  return inFrame_ ? frames_.size() - 1 : frames_.size();
}

std::span<const MockRenderer2D::RenderCall> MockRenderer2D::Frame( size_t frame ) const {
  if ( frame >= FrameCount() )
    util::Fail( "Frame {} has not ended: {} frames have.", frame, FrameCount() );

  return frames_[frame];
}

std::span<const MockRenderer2D::RenderCall> MockRenderer2D::LastFrame() const {
  if ( FrameCount() == 0 ) util::Fail( "No frame has ended." );

  return frames_[FrameCount() - 1];
}

}
