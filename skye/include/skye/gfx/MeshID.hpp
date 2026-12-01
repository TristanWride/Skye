#pragma once

#include "skye/IDAllocator.hpp"
#include "skye/IDConfig.hpp"

#include <cstdint>

namespace skye::gfx {

/// Identifies a mesh created by a RenderSystem2D. 0 is never a valid mesh.
using MeshID = uint32_t;

/// In debug builds, 16 generation bits leave 16 index bits, 65535 meshes alive at once, and a destroyed mesh's ID stays
/// stale through 2^16 reuses of its slot. In release builds there are no generations (see ID_GENERATIONS).
inline constexpr unsigned MESH_GENERATION_BITS = GenerationBitsFor( 16 );

/// Hands out MeshIDs; its IndexOf() gives the slot a backend can keep a mesh in.
using MeshIDAllocator = IDAllocator<MeshID, MESH_GENERATION_BITS>;

}
