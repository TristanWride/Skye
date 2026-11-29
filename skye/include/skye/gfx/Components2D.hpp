#pragma once

#include "skye/WindowID.hpp"

#include <array>
#include <cstdint>

namespace skye::gfx {

// Where an entity is in the 2D world. World space is y-up, in world units.
struct Transform2D {
  std::array<float, 2> position{};
  float                rotation = 0; // Radians, counter-clockwise.

  // Compares every field.
  friend bool operator==( const Transform2D &, const Transform2D & ) = default;
};

// A solid-colour rectangle centred on the entity's Transform2D, rotated with it. Drawn only for entities that also
// have a Transform2D. Named ColourRect rather than Rectangle, which <windows.h> declares as a global function.
struct ColourRect {
  std::array<float, 2> size{ 1, 1 };         // World units.
  std::array<float, 4> colour{ 1, 1, 1, 1 }; // RGBA with straight (not premultiplied) alpha, alpha-blended.
  int32_t              layer = 0;            // Higher layers draw on top. Within a layer, lower entity indices draw first.

  // Compares every field.
  friend bool operator==( const ColourRect &, const ColourRect & ) = default;
};

// Renders every ColourRect into a window. Windows with no camera are not rendered.
struct Camera2D {
  WindowID             window = 0;
  std::array<float, 2> position{};                // World position shown at the window's centre.
  float                zoom = 1;                  // Window coordinates per world unit.
  std::array<float, 4> clearColour{ 0, 0, 0, 1 }; // RGBA the window is cleared to first.

  // Compares every field.
  friend bool operator==( const Camera2D &, const Camera2D & ) = default;
};

}
