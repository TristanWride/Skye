#pragma once

#include <array>
#include <cstdint>

namespace skye::testing {

/// A unit square centred on the origin: bottom-left, bottom-right, top-left, top-right, as two counter-clockwise
/// triangles.
inline constexpr auto SQUARE_POSITIONS = std::array<std::array<float, 2>, 4>{ { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { -0.5f, 0.5f }, { 0.5f, 0.5f } } };
inline constexpr auto SQUARE_INDICES   = std::array<uint32_t, 6>{ 0, 1, 2, 2, 1, 3 };

/// A counter-clockwise triangle pointing up, from ( -1, -1 ) to ( 1, 1 ).
inline constexpr auto TRIANGLE_POSITIONS = std::array<std::array<float, 2>, 3>{ { { 0, 1 }, { -1, -1 }, { 1, -1 } } };
inline constexpr auto TRIANGLE_INDICES   = std::array<uint32_t, 3>{ 0, 1, 2 };

}
