#pragma once

#include "skye/gfx/MeshID.hpp"

#include <array>
#include <cstdint>
#include <span>

namespace skye::gfx {

/// One mesh to draw, in world space: the plain data RenderSystem2D gathers from the ECS each frame and hands to backends.
/// Tightly packed, 40 bytes, with no padding, so backends can copy them cheaply.
struct MeshInstance {
  std::array<float, 2> position{};    ///< World units (y-up), where the mesh's local origin goes.
  std::array<float, 2> scale{};       ///< Applied to the local vertices before rotating.
  std::array<float, 4> colour{};      ///< RGBA, straight alpha. Alpha below 1 makes the instance translucent (see IsOpaque()).
  float                rotation{ 0 }; ///< Radians, counter-clockwise about the local origin.
  MeshID               mesh{ 0 };

  /// Compares every field.
  friend bool operator==( const MeshInstance &, const MeshInstance & ) = default;
};

static_assert( sizeof( MeshInstance ) == 40, "Backends rely on MeshInstance being tightly packed." );

/// How a frame's meshes map onto a render target: the world position at its centre, the scale, and what it is cleared to.
struct View2D {
  std::array<float, 2> position{};
  float                zoom{ 1 }; ///< Target coordinates per world unit (window coordinates for a window).
  std::array<float, 4> clearColour{ 0, 0, 0, 1 };

  /// Compares every field.
  friend bool operator==( const View2D &, const View2D & ) = default;
};

/// Returns whether the instance is opaque: whether its colour's alpha is not below 1 (so 1, more, or NaN). Opaque
/// instances hide whatever is under them, so backends may draw them in any order and sort out what is on top with a
/// depth buffer; translucent ones (alpha below 1) are blended over what is under them, in order. Textures will add
/// their own rule later.
[[nodiscard]] bool IsOpaque( const MeshInstance & instance ) noexcept;

/// Draws 2D meshes into one render target: today a window's swapchain. An implementation detail of RenderSystem2D: each
/// implementation makes its own kind (see RenderSystem2D::CreateWindowTarget()) and owns the meshes the instances name,
/// and RenderSystem2D draws with them only between its BeginFrame() and EndFrame(). A target is bound to its window for
/// good, so drawing never looks a window up.
///
/// The first Render() of a target in a frame clears it to the view's clear colour; later ones draw over it. Instances
/// come in draw order, bottom first, and the result is as if each were drawn over the ones before it, translucent ones
/// alpha-blended. Backends need not draw them in that order: they may draw the opaque instances (see IsOpaque()) first,
/// grouped by mesh and with a depth buffer keeping the later ones on top, then the translucent ones in span order.
/// Triangles that wind counter-clockwise in world space (y-up) are front faces; back faces are culled. An instance
/// whose scale has exactly one negative component is mirrored, which reverses its winding, so for it the triangles that
/// were counter-clockwise in the mesh are kept.
/// A target must be destroyed before the render system that made it and before its window is closed, and not during a
/// frame in which it was rendered. Not thread-safe.
class RenderTarget2D {
public:
  /// Does nothing itself: each implementation releases what it holds.
  virtual ~RenderTarget2D() = default;

  /// Draws the instances through the view. The span need only stay valid during the call. Fails if the render system
  /// has no frame started or an instance's mesh does not exist.
  virtual void Render( const View2D & view, std::span<const MeshInstance> instances ) = 0;
};

}
