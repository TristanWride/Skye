#include "skye/gfx/Renderer2D.hpp"

#include "skye/Util.hpp"

#include <cstddef>

namespace skye::gfx {

namespace {

constexpr std::string_view GRAPHICS_CONFIG_PREFIX = "graphics";
constexpr size_t           ALPHA                  = 3; // The colour's last channel.
constexpr size_t           INDICES_PER_TRIANGLE   = 3;

}

bool IsOpaque( const MeshInstance & instance ) noexcept {
  // Written as "not below 1" so that a NaN alpha, which would blend into garbage, counts as opaque.
  return !( instance.colour[ALPHA] < 1 );
}

std::string GraphicsConfigName( std::string_view backendID ) {
  return std::string{ GRAPHICS_CONFIG_PREFIX } + MENU_GROUP_SEPARATOR + std::string{ backendID };
}

void ValidateMeshGeometry( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  if ( positions.empty() ) util::Fail( "A mesh needs at least one vertex." );
  if ( indices.empty() || indices.size() % INDICES_PER_TRIANGLE != 0 )
    util::Fail( "A mesh needs a non-zero multiple of 3 indices (whole triangles), not {}.", indices.size() );

  for ( size_t i = 0; i < indices.size(); ++i )
    if ( indices[i] >= positions.size() )
      util::Fail( "Index {} is {}, past the mesh's {} vertices.", i, indices[i], positions.size() );
}

}
