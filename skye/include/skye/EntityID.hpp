#pragma once

#include "skye/IDConfig.hpp"

#include <cstdint>

namespace skye {

using EntityID = uint32_t;

// In debug builds, 14 generation bits leave 18 index bits: one per entity EntityRegistry can hold. In release builds
// there are no generations (see ID_GENERATIONS) and every bit is index.
inline constexpr unsigned ENTITY_GENERATION_BITS = GenerationBitsFor( 14 );

}
