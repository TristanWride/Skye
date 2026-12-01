#include "skye/gfx/RenderTarget2D.hpp"

#include <cstddef>

namespace skye::gfx {

namespace {

constexpr size_t ALPHA = 3; ///< The colour's last channel.

}

bool IsOpaque( const MeshInstance & instance ) noexcept {
  // Written as "not below 1" so that a NaN alpha, which would blend into garbage, counts as opaque.
  return !( instance.colour[ALPHA] < 1 );
}

}
