#pragma once

#include <cstdint>

namespace skye {

// Minimal 2D integer vector, a placeholder until Skye has a maths library. Used where the platform works in whole
// units, such as window sizes and positions.
struct IVec2 {
  int32_t x = 0;
  int32_t y = 0;

  // Compares both components.
  [[nodiscard]] friend constexpr bool operator==( const IVec2 &, const IVec2 & ) noexcept = default;
};

}
