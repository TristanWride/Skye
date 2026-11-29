#pragma once

#include "skye/IDAllocator.hpp"

#include <cstdint>

namespace skye::gfx {

// Identifies a mesh created by a RenderSystem. 0 is never a valid mesh.
using MeshID = uint32_t;

// 16 generation bits leave 16 index bits, 65535 meshes alive at once. A destroyed mesh's ID stays stale through 2^16
// reuses of its slot.
inline constexpr unsigned MESH_GENERATION_BITS = 16;

// Hands out MeshIDs; its IndexOf() gives the slot a backend can keep a mesh in.
using MeshIDAllocator = IDAllocator<MeshID, MESH_GENERATION_BITS>;

}
