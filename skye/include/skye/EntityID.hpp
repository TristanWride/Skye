#pragma once

#include "skye/IDConfig.hpp"

#include <cstdint>
#include <limits>

namespace skye {

using EntityID = uint32_t;

/// Generation bits of an entity ID in debug builds.
inline constexpr unsigned ENTITY_DEBUG_GENERATION_BITS = 14;

/// The index bits left in a debug build's entity ID: one per entity EntityRegistry can hold, in every build.
inline constexpr unsigned ENTITY_INDEX_BITS = std::numeric_limits<EntityID>::digits - ENTITY_DEBUG_GENERATION_BITS;

/// In debug builds, ENTITY_DEBUG_GENERATION_BITS generation bits leave ENTITY_INDEX_BITS index bits. In release builds
/// there are no generations (see ID_GENERATIONS) and every bit is index.
inline constexpr unsigned ENTITY_GENERATION_BITS = GenerationBitsFor( ENTITY_DEBUG_GENERATION_BITS );

/// The first ID an entity registry hands out.
inline constexpr EntityID FIRST_ENTITY_ID = 0;

}
