#pragma once

#include "skye/Options.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/RenderTarget2D.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skye::gfx {

// Fails unless the vertices and triangle indices make a valid mesh: at least one vertex, a non-zero multiple of 3
// indices, and every index less than the vertex count.
void ValidateMeshGeometry( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices );

// Returns the name a backend's config file is registered under with the ConfigManager: "graphics." and its ID, such as
// "graphics.sdl_gpu", kept in config/graphics/sdl_gpu.ini under the default root. Each backend has its own file, so
// switching backends keeps each one's choices.
[[nodiscard]] std::string GraphicsConfigName( std::string_view backendID );

// The graphics device of a backend (SDL_GPU, and later others): the interface every backend implements. It owns what
// all windows share: the GPU, its shaders and pipelines, the meshes' geometry, the options and the saved config. What
// belongs to one window is its RenderTarget2D, made by CreateWindowTarget(). Game code does not call it; RenderSystem
// does. Meshes are created once and drawn by ID; each frame is:
//
//   device.BeginFrame();
//   target->Render( view, instances ); // Any number of times, for any targets of this device.
//   device.EndFrame();                 // Presents every target rendered since BeginFrame().
//
// Mesh IDs are chosen by the caller (RenderSystem), which validates the geometry and passes only IDs of live meshes.
// Meshes can be created and destroyed at any time, including during a frame; a Render() already made keeps drawing
// the meshes as they were.
// Each vertex attribute is its own stream (today only positions), so later attributes such as texture coordinates
// can be added beside them.
// Each backend describes the options it supports on this device (antialiasing, vsync and the like) through
// GetOptions(), so a generic menu can offer them, and names itself with a stable BackendID(). Options may be changed at
// any time; a change made during a frame takes effect once the frame has ended.
// Saved options: each backend keeps its own config file, registered with the ConfigManager it is constructed with
// under GraphicsConfigName( BackendID() ), and reads it itself while it is constructed, so the first frame uses the saved
// choices and code outside the backend never handles graphics config. Reading never fails: what the backend skips (lines
// that do not parse, unknown options, values it does not take on this device) keeps its default and is reported
// through TakeConfigMessages(). Nothing is written until SaveConfig() or RestoreDefaults().
// Every target must be destroyed before the device. Not thread-safe.
class GraphicsDevice2D {
public:
  virtual ~GraphicsDevice2D() = default;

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

  // Stores a mesh under an ID, for targets to draw: its vertices' positions in local space, and counter-clockwise
  // triangles as indices into them. The spans need only stay valid during the call. Fails if the ID is 0 or in use, or
  // the geometry is invalid (see ValidateMeshGeometry()).
  virtual void CreateMesh( MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) = 0;

  // Forgets a mesh, so its ID may be reused. Fails if no mesh has the ID.
  virtual void DestroyMesh( MeshID mesh ) = 0;

  // Starts a frame. Fails if a frame is already started.
  virtual void BeginFrame() = 0;

  // Ends the frame and presents every target rendered in it. Fails if no frame is started.
  virtual void EndFrame() = 0;

  // Makes the render target that draws into the open window. The target is for that window alone, so it holds what it
  // needs of it and never looks the window up again. The window must stay open until the target is destroyed: closing
  // it first is a bug, which the platform's window manager fails on where it can tell. Fails if the window is not open.
  [[nodiscard]] virtual std::unique_ptr<RenderTarget2D> CreateWindowTarget( WindowID window ) = 0;
};

}
