#pragma once

namespace skye {

// Minimal 2D vector, a placeholder until Skye has a maths library.
struct Vec2 {
  float x = 0.0f;
  float y = 0.0f;

  // Compares both components exactly.
  [[nodiscard]] friend constexpr bool operator==( const Vec2 &, const Vec2 & ) noexcept = default;
};

}
