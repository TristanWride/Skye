#pragma once

#include "skye/WindowID.hpp"

#include <array>
#include <span>

namespace skye::gfx {

// One rectangle to draw, in world space: the plain data RenderSystem gathers from the ECS each frame and backends
// upload as is. Tightly packed, 36 bytes, with no padding, so backends can copy an array of them byte for byte.
struct QuadInstance {
  std::array<float, 2> position{};   // Centre, in world units (y-up).
  std::array<float, 2> size{};       // World units.
  std::array<float, 4> colour{};     // RGBA, straight alpha.
  float                rotation = 0; // Radians, counter-clockwise about the centre.

  // Compares every field.
  friend bool operator==( const QuadInstance &, const QuadInstance & ) = default;
};

static_assert( sizeof( QuadInstance ) == 36, "Backends rely on QuadInstance being tightly packed." );

// How a frame's quads map onto a render target: the world position at its centre, the scale, and what it is cleared to.
struct View2D {
  std::array<float, 2> position{};
  float                zoom = 1; // Target coordinates per world unit (window coordinates for a window).
  std::array<float, 4> clearColour{ 0, 0, 0, 1 };

  // Compares every field.
  friend bool operator==( const View2D &, const View2D & ) = default;
};

// Draws 2D quads into windows: the interface every graphics backend (SDL_GPU, and later others) implements. Game code
// does not call it; RenderSystem does, once per frame:
//
//   renderer.BeginFrame();
//   renderer.Render( window, view, quads ); // Any number of times, for any open windows.
//   renderer.EndFrame();                    // Presents every window rendered since BeginFrame().
//
// The first Render() of a window in a frame clears it to the view's clear colour; later ones draw over it. Quads are
// drawn in span order, each over the ones before it, alpha-blended.
// Not thread-safe.
class Renderer2D {
public:
  virtual ~Renderer2D() = default;

  // Starts a frame. Fails if a frame is already started.
  virtual void BeginFrame() = 0;

  // Draws the quads into the open window through the view. The span need only stay valid during the call. Fails if no
  // frame is started or the window is not open.
  virtual void Render( WindowID window, const View2D & view, std::span<const QuadInstance> quads ) = 0;

  // Ends the frame and presents every window rendered in it. Fails if no frame is started.
  virtual void EndFrame() = 0;
};

}
