#pragma once

#include "skye/Options.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/MeshID.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skye::gfx {

// One mesh to draw, in world space: the plain data RenderSystem gathers from the ECS each frame and hands to backends.
// Tightly packed, 40 bytes, with no padding, so backends can copy them cheaply.
struct MeshInstance {
  std::array<float, 2> position{};   // World units (y-up), where the mesh's local origin goes.
  std::array<float, 2> scale{};      // Applied to the local vertices before rotating.
  std::array<float, 4> colour{};     // RGBA, straight alpha. Alpha below 1 makes the instance translucent (see IsOpaque()).
  float                rotation = 0; // Radians, counter-clockwise about the local origin.
  MeshID               mesh     = 0;

  // Compares every field.
  friend bool operator==( const MeshInstance &, const MeshInstance & ) = default;
};

static_assert( sizeof( MeshInstance ) == 40, "Backends rely on MeshInstance being tightly packed." );

// How a frame's meshes map onto a render target: the world position at its centre, the scale, and what it is cleared to.
struct View2D {
  std::array<float, 2> position{};
  float                zoom = 1; // Target coordinates per world unit (window coordinates for a window).
  std::array<float, 4> clearColour{ 0, 0, 0, 1 };

  // Compares every field.
  friend bool operator==( const View2D &, const View2D & ) = default;
};

// Returns whether the instance is opaque: whether its colour's alpha is not below 1 (so 1, more, or NaN). Opaque
// instances hide whatever is under them, so backends may draw them in any order and sort out what is on top with a
// depth buffer; translucent ones (alpha below 1) are blended over what is under them, in order. Textures will add their
// own rule later.
[[nodiscard]] bool IsOpaque( const MeshInstance & instance ) noexcept;

// Fails unless the vertices and triangle indices make a valid mesh: at least one vertex, a non-zero multiple of 3
// indices, and every index less than the vertex count.
void ValidateMeshGeometry( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices );

// Returns the name a backend's config file is registered under with the ConfigManager: "graphics." and its ID, such as
// "graphics.sdl_gpu", kept in config/graphics/sdl_gpu.ini under the default root. Each backend has its own file, so
// switching backends keeps each one's choices.
[[nodiscard]] std::string GraphicsConfigName( std::string_view backendID );

// Draws 2D meshes into windows: the interface every graphics backend (SDL_GPU, and later others) implements. Game code
// does not call it; RenderSystem does. Meshes are created once and drawn by ID; each frame is:
//
//   renderer.BeginFrame();
//   renderer.Render( window, view, instances ); // Any number of times, for any open windows.
//   renderer.EndFrame();                        // Presents every window rendered since BeginFrame().
//
// The first Render() of a window in a frame clears it to the view's clear colour; later ones draw over it. Instances
// come in draw order, bottom first, and the result is as if each were drawn over the ones before it, translucent ones
// alpha-blended. Backends need not draw them in that order: they may draw the opaque instances (see IsOpaque()) first,
// grouped by mesh and with a depth buffer keeping the later ones on top, then the translucent ones in span order.
// Triangles that wind counter-clockwise in world
// space (y-up) are front faces; back faces are culled. An instance whose scale has exactly one negative component is
// mirrored, which reverses its winding, so for it the triangles that were counter-clockwise in the mesh are kept.
// Each vertex attribute is its own stream (today only positions), so later attributes such as texture coordinates
// can be added beside them.
// Mesh IDs are chosen by the caller (RenderSystem), which validates the geometry and passes only IDs of live meshes.
// Meshes can be created and destroyed at any time, including during a frame; a Render() already made keeps drawing
// the meshes as they were.
// Each backend describes the options it supports on this device (antialiasing, vsync and the like) through
// GetOptions(), so a generic menu can offer them, and names itself with a stable BackendID(). Options may be changed at
// any time; a change made during a frame takes effect once the frame has ended.
// Saved options: each backend keeps its own config file, registered with the ConfigManager it is constructed with
// under GraphicsConfigName( BackendID() ), and reads it itself while it is constructed, so the first frame uses the saved
// choices and code outside the backend never handles graphics config. Reading never fails: what the backend skips (lines
// that do not parse, unknown options, values it does not take on this device) keeps its default and is reported
// through TakeConfigMessages(). Nothing is written until SaveConfig() or RestoreDefaults().
// Not thread-safe.
class Renderer2D {
public:
  virtual ~Renderer2D() = default;

  // Returns the backend's stable name, such as "sdl_gpu": lower case, never translated, and the same in every version,
  // since its config file is named after it (see GraphicsConfigName()).
  [[nodiscard]] virtual std::string_view BackendID() const noexcept = 0;

  // Returns the options the backend supports on this device, with only the choices the device can do.
  [[nodiscard]] virtual Options & GetOptions() = 0;

  // Saves the options to the backend's config file, replacing it. Returns why if the storage could not write.
  [[nodiscard]] virtual std::expected<void, std::string> SaveConfig() = 0;

  // Resets every option to its default and removes the backend's config file, so the defaults are used from then on,
  // including after a restart. Returns why if the storage could not remove it; the options are reset regardless.
  [[nodiscard]] virtual std::expected<void, std::string> RestoreDefaults() = 0;

  // Returns the messages about what loading the saved options skipped since the last call, and forgets them, for the
  // platform layer to log.
  [[nodiscard]] virtual std::vector<std::string> TakeConfigMessages() = 0;

  // Stores a mesh under an ID, for Render() to draw: its vertices' positions in local space, and counter-clockwise
  // triangles as indices into them. The spans need only stay valid during the call. Fails if the ID is 0 or in use, or
  // the geometry is invalid (see ValidateMeshGeometry()).
  virtual void CreateMesh( MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) = 0;

  // Forgets a mesh, so its ID may be reused. Fails if no mesh has the ID.
  virtual void DestroyMesh( MeshID mesh ) = 0;

  // Starts a frame. Fails if a frame is already started.
  virtual void BeginFrame() = 0;

  // Draws the instances into the open window through the view. The span need only stay valid during the call. Fails if
  // no frame is started, the window is not open or an instance's mesh does not exist.
  virtual void Render( WindowID window, const View2D & view, std::span<const MeshInstance> instances ) = 0;

  // Ends the frame and presents every window rendered in it. Fails if no frame is started.
  virtual void EndFrame() = 0;
};

}
