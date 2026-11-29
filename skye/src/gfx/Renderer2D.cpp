#include "skye/gfx/Renderer2D.hpp"

#include "skye/Util.hpp"

#include <cstddef>

namespace skye::gfx {

bool IsOpaque( const MeshInstance & instance ) noexcept {
  // Written as "not below 1" so that a NaN alpha, which would blend into garbage, counts as opaque.
  return !( instance.colour[3] < 1 );
}

std::string GraphicsConfigName( std::string_view backendID ) {
  return "graphics." + std::string{ backendID };
}

void ValidateMeshGeometry( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  if ( positions.empty() ) util::Fail( "A mesh needs at least one vertex." );
  if ( indices.empty() || indices.size() % 3 != 0 )
    util::Fail( "A mesh needs a non-zero multiple of 3 indices (whole triangles), not {}.", indices.size() );

  for ( size_t i = 0; i < indices.size(); ++i )
    if ( indices[i] >= positions.size() )
      util::Fail( "Index {} is {}, past the mesh's {} vertices.", i, indices[i], positions.size() );
}

}
