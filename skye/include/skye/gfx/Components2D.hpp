#pragma once

#include "skye/WindowID.hpp"
#include "skye/gfx/MeshID.hpp"

#include <array>
#include <cstdint>

namespace skye::gfx {

/// Where an entity is in the 2D world. World space is y-up, in world units. A mesh's local vertices are scaled, then
/// rotated, then moved to the position.
struct Transform2D {
  std::array<float, 2> position{};
  std::array<float, 2> scale{ 1, 1 }; ///< Per local axis; negative values mirror.
  float                rotation{ 0 }; ///< Radians, counter-clockwise.

  /// Compares every field.
  friend bool operator==( const Transform2D &, const Transform2D & ) = default;
};

/// Draws a mesh (made with RenderSystem2D::CreateMesh()) in one solid colour, placed by the entity's Transform2D. Drawn
/// only for entities that also have a Transform2D. The mesh must be alive when RenderSystem2D::Render() runs: an entity
/// whose mesh is 0, destroyed or stale is a bug, and Render() fails for it.
struct Mesh2D {
  MeshID               mesh{ 0 };
  std::array<float, 4> colour{ 1, 1, 1, 1 }; ///< RGBA, straight (not premultiplied) alpha. Below 1, blended; else opaque.
  int32_t              layer{ 0 };           ///< Higher layers draw on top. Within a layer, lower entity indices draw first.

  /// Compares every field.
  friend bool operator==( const Mesh2D &, const Mesh2D & ) = default;
};

/// Renders every Mesh2D into a window. Windows with no camera are not rendered.
struct Camera2D {
  WindowID             window{ NO_WINDOW };
  std::array<float, 2> position{};                ///< World position shown at the window's centre.
  float                zoom{ 1 };                 ///< Window coordinates per world unit.
  std::array<float, 4> clearColour{ 0, 0, 0, 1 }; ///< RGBA the window is cleared to first.

  /// Compares every field.
  friend bool operator==( const Camera2D &, const Camera2D & ) = default;
};

}
