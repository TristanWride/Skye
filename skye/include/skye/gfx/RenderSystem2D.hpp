#pragma once

#include "skye/ComponentStorage.hpp"
#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/Options.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/RenderTarget2D.hpp"
#include "skye/window/WindowManager.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace skye::gfx {

// Fails unless the vertices and triangle indices make a valid mesh: at least one vertex, a non-zero multiple of 3
// indices, and every index less than the vertex count.
void ValidateMeshGeometry( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices );

// Returns the name an implementation's config file is registered under with the ConfigManager: "graphics." and its
// backend ID, such as "graphics.sdl_gpu", kept in config/graphics/sdl_gpu.ini under the default root. Each
// implementation has its own file, so switching implementations keeps each one's choices.
[[nodiscard]] std::string GraphicsConfigName( std::string_view backendID );

// The component types RenderSystem2D stores.
template <class T>
concept RenderComponent = std::same_as<T, Transform2D> || std::same_as<T, Mesh2D> || std::same_as<T, Camera2D>;

// Draws the 2D world: owns every mesh and every Transform2D, Mesh2D and Camera2D component, and once per frame turns
// them into mesh instances for its render targets. Games draw only by giving entities these components; there are no
// immediate draw calls.
//
// This is the backend-independent part of 2D rendering, and abstract: each backend (SDL_GPU, and later others) has an
// implementation, which owns what all windows share (the GPU, its shaders, the meshes' geometry, the options and the
// saved config) and makes the RenderTarget2D of each window. Which implementation an app uses is chosen at start by
// name (see FindRenderSystem2D()). Rendering in 3D will be a separate render system with its own implementations.
// A window is drawn by at most one render system: making a target for a window claims it with the window manager (see
// WindowManager::ClaimWindow()), which fails if another render system already has it, and destroying the target
// releases the claim. A claimed window cannot be closed.
//
// The component and mesh functions below are not virtual: they are the hot path and the same for every backend. What
// differs is virtual: the options menu functions (public) and the backend hooks (protected), which this class calls to
// upload and discard meshes, to begin and end frames and to make window targets.
//
// Meshes are made once with CreateMesh(), which hands the geometry to the backend, and referenced from Mesh2D
// components by MeshID. Destroying a mesh while entities still reference it is a bug: Render() fails for them (in
// debug builds, where IDs are generational, so a later mesh reusing the slot is caught too).
//
// Each window with cameras has one RenderTarget2D, owned here: made when the first camera for the window is added and
// destroyed when the last camera for it is removed (or its entity destroyed), so a game just opens a window and adds a
// Camera2D. A camera remembers its target, so Render() compares the camera's window with the one it remembers (one
// integer compare) and looks a target up only when they differ: a game that changed Camera2D::window to retarget the
// camera. The old window's target is released then, in the next Render(), so after retargeting a camera render a frame
// before closing the window it left. Closing a window that still has a target (so a camera) is a bug: the window
// manager fails, since the target has claimed it. So retarget or destroy a camera before closing its window. A camera is
// never skipped for its window.
//
// Each Render():
// 1. Gathers every entity with both a Transform2D and a Mesh2D of a live mesh into one contiguous array of
//    MeshInstance values, sorted by layer (lowest first) and, within a layer, by entity index, so the order is
//    deterministic. The array's capacity is kept from frame to frame. This order is the draw order for opaque and
//    translucent instances alike: the backend draws opaque ones out of order but keeps the later ones on top (see
//    RenderTarget2D), so it is also the depth order, however sparse the layer values are.
// 2. For each Camera2D, in entity index order, hands its view and every instance to the camera's target, which draws
//    them in one go. Windows with no camera are not rendered.
// The components are stored in ComponentStorages registered with the registry, so EntityRegistry::DestroyEntity()
// removes them. The registry and window manager must outlive the system, which destroys its targets (so windows must
// outlive it too).
//
// Destruction: this class's destructor cannot call the backend hooks, since the implementation is already gone by then.
// So every implementation calls ReleaseResources() first in its own destructor, which destroys every target and every
// live mesh through the hooks while the implementation still exists.
// Not thread-safe.
class RenderSystem2D {
private:
  // An instance with what it is sorted by.
  struct SortedInstance {
    int32_t      layer{ 0 };
    EntityID     index{ 0 };
    MeshInstance instance;
  };

  struct SortedCamera {
    EntityID         index{ 0 };
    Camera2D         camera;
    RenderTarget2D * target{ nullptr };
  };

  // A window's target, and how many cameras use it.
  struct WindowTarget {
    WindowID                        window{ NO_WINDOW };
    std::unique_ptr<RenderTarget2D> target;
    size_t                          cameras{ 0 };
  };

  // The target a camera uses: the window it was made for, and the target. Cold, by entity index, next to cameras_.
  struct CameraTarget {
    WindowID       window{ NO_WINDOW };
    WindowTarget * target{ nullptr }; // Null if the entity has no camera.
  };

private:
  EntityRegistry &              registry_;
  window::WindowManager &       windows_;
  ComponentStorage<Transform2D> transforms_;
  ComponentStorage<Mesh2D>      meshComponents_;
  ComponentStorage<Camera2D>    cameras_;
  MeshIDAllocator               meshIDs_{ 1 }; // 0 is reserved as never valid.
  std::vector<MeshID>           liveMeshes_;   // By MeshID index: the live ID in that slot, or 0.
  std::vector<SortedInstance>   sorted_;       // Kept between frames for its capacity.
  std::vector<MeshInstance>     instances_;    // Kept between frames for its capacity.
  std::vector<SortedCamera>     frameCameras_;
  // Stable addresses, which cameraTargets_ points at. Few: one per window with a camera, so searched only on change.
  std::vector<std::unique_ptr<WindowTarget>> targets_;
  std::vector<CameraTarget>                  cameraTargets_; // By entity index.
  std::vector<std::string>                   addedMessages_; // Cold: see AddConfigMessage().

public:
  // Registers the component types with the registry. Fails if another system has registered any of them.
  explicit RenderSystem2D( EntityRegistry & registry, window::WindowManager & windows );

  // Neither copyable nor movable: the registry's release callbacks point at this system's storages.
  RenderSystem2D( const RenderSystem2D & )             = delete;
  RenderSystem2D & operator=( const RenderSystem2D & ) = delete;
  RenderSystem2D( RenderSystem2D && )                  = delete;
  RenderSystem2D & operator=( RenderSystem2D && )      = delete;

  // Does not touch the backend: an implementation must have called ReleaseResources() already.
  virtual ~RenderSystem2D();

  // Returns the backend's stable name, such as "sdl_gpu": lower case, never translated, and the same in every version,
  // since its config file is named after it (see GraphicsConfigName()).
  [[nodiscard]] virtual std::string_view BackendID() const noexcept = 0;

  // Returns the options the backend supports, with only the choices it can do (antialiasing, vsync and the like), so a
  // generic menu can offer them. Options may be changed at any time; a change made during a frame takes effect once
  // the frame has ended.
  [[nodiscard]] virtual Options & GetOptions() = 0;

  // Saves the options to the backend's config file, replacing it. Returns why if the storage could not write.
  [[nodiscard]] virtual std::expected<void, std::string> SaveConfig() = 0;

  // Resets every option to its default and removes the backend's config file, so the defaults are used from then on,
  // including after a restart. Returns why if the storage could not remove it; the options are reset regardless.
  [[nodiscard]] virtual std::expected<void, std::string> RestoreDefaults() = 0;

  // Returns the messages about what loading the saved config skipped (the choice of backend, see AddConfigMessage(),
  // then the backend's options, see TakeBackendConfigMessages()) since the last call, and forgets them, for the
  // platform layer to log.
  [[nodiscard]] std::vector<std::string> TakeConfigMessages();

  // Adds a message for TakeConfigMessages() to return, for what was skipped before this system existed, such as a saved
  // backend choice that is not available (see FindRenderSystem2D()).
  void AddConfigMessage( std::string message );

  // Creates a mesh from its vertices' positions (in the mesh's local space, y-up) and triangles (each three indices into
  // the vertices), and hands it to the backend. Triangles must wind counter-clockwise: back faces (clockwise ones)
  // are culled. An instance mirrored by its Transform2D's scale (one negative component) still shows its front faces.
  // A unit rectangle is positions ( -0.5, -0.5 ), ( 0.5, -0.5 ), ( -0.5, 0.5 ), ( 0.5, 0.5 ) with indices 0, 1, 2, 2, 1,
  // 3. The spans need only stay valid during the call. Fails if there are no vertices, the index count is 0 or not a
  // multiple of 3, or an index is out of range.
  [[nodiscard]] MeshID CreateMesh( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices );

  // Destroys a mesh. Entities must stop referencing it first: Render() fails for an entity whose Mesh2D names a
  // destroyed mesh (in debug builds). Fails if the mesh is not alive (never created, already destroyed, or a stale ID).
  void DestroyMesh( MeshID mesh );

  // Fails if the mesh ID is dead or stale. Does nothing in builds without generations (see ID_GENERATIONS), where
  // Render() still fails for a destroyed mesh, in the backend. A debug check only: never branch on it or rely on it
  // for behaviour.
  constexpr void CheckID( MeshID mesh ) const {
    meshIDs_.CheckID( mesh );
  }

  // Returns whether the mesh is alive: created and not yet destroyed. Without generations (release builds) a destroyed
  // mesh's reused ID looks alive, so use it to answer a question, never to decide whether to draw.
  [[nodiscard]] bool IsMeshAlive( MeshID mesh ) const noexcept;

  // Gives the entity a T component. A camera also gets its window's target, made if the window has none yet. Fails if
  // the entity is not alive or already has a T, or (for a camera) if the window is not open or another render system
  // draws it.
  template <RenderComponent T>
  void AddComponent( EntityID entity, T component ) {
    if constexpr ( std::same_as<T, Camera2D> )
      AddCamera( entity, std::move( component ) );
    else
      StorageOf<T>( *this ).Create( entity, std::move( component ) );
  }

  // Removes the entity's T component. A camera also lets go of its target, destroying it if no other camera uses it, so
  // its window can be closed. Fails if it has none.
  template <RenderComponent T>
  void RemoveComponent( EntityID entity ) {
    if constexpr ( std::same_as<T, Camera2D> )
      RemoveCamera( entity );
    else
      StorageOf<T>( *this ).Destroy( entity );
  }

  // Returns whether the entity has a T component.
  template <RenderComponent T>
  [[nodiscard]] bool HasComponent( EntityID entity ) const {
    return registry_.HasComponent<T>( entity );
  }

  // Returns the entity's T component, to read or change, as a const reference on a const system. Fails if it has none.
  template <RenderComponent T, class Self>
  [[nodiscard]] auto & GetComponent( this Self & self, EntityID entity ) {
    return StorageOf<T>( self ).GetForEntity( entity );
  }

  // Draws one frame of every camera's view, as the class comment describes. Skye's app runner calls it once per frame.
  void Render();

protected:
  // Destroys every target, while its window is still open, then every mesh still alive in the backend, so none is left
  // behind under an ID nothing owns. Every implementation calls it first in its destructor, before it destroys anything
  // the hooks use. Safe to call again: it then does nothing.
  void ReleaseResources();

  // Returns the messages about what loading the backend's saved options skipped since the last call, and forgets them.
  // TakeConfigMessages() returns them after the messages added by AddConfigMessage().
  [[nodiscard]] virtual std::vector<std::string> TakeBackendConfigMessages() = 0;

  // Stores a mesh under an ID, for targets to draw: its vertices' positions in local space, and counter-clockwise
  // triangles as indices into them. The spans need only stay valid during the call. Called with IDs this class chose and
  // geometry it validated (see ValidateMeshGeometry()). Fails if the ID is 0 or in use, or the geometry is invalid.
  virtual void UploadMesh( MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) = 0;

  // Forgets a mesh, so its ID may be reused. Fails if no mesh has the ID.
  virtual void DiscardMesh( MeshID mesh ) = 0;

  // Starts a frame. Fails if a frame is already started.
  virtual void BeginFrame() = 0;

  // Ends the frame and presents every target rendered in it. Fails if no frame is started.
  virtual void EndFrame() = 0;

  // Makes the render target that draws into the open window, which this class has claimed for itself. The target is for
  // that window alone, so it holds what it needs of it and never looks the window up again. The window stays open until
  // the target is destroyed. Fails if the window is not open.
  [[nodiscard]] virtual std::unique_ptr<RenderTarget2D> CreateWindowTarget( WindowID window ) = 0;

private:
  // Returns T's storage, as a const reference on a const system.
  template <RenderComponent T, class Self>
  [[nodiscard]] static auto & StorageOf( Self & self ) noexcept {
    if constexpr ( std::same_as<T, Transform2D> )
      return self.transforms_;
    else if constexpr ( std::same_as<T, Mesh2D> )
      return self.meshComponents_;
    else
      return self.cameras_;
  }

  // Fills instances_ with every drawable entity's instance, in draw order.
  void GatherInstances();

  // Fills frameCameras_ with every camera and its target, in entity index order, moving each camera whose window
  // changed to the new window's target.
  void GatherCameras();

  // Gives the entity the camera, and the target of its window.
  void AddCamera( EntityID entity, Camera2D camera );

  // Removes the entity's camera, and lets go of its target.
  void RemoveCamera( EntityID entity );

  // Makes the entity's camera use the window's target, made if new, and lets go of the one it used.
  void SetCameraTarget( EntityID entity, WindowID window );

  // Lets go of the entity's camera target, destroying it if no other camera uses it. Does nothing without one.
  void ReleaseCameraTarget( EntityID entity );

  // Returns the window's target, made if new (claiming the window), counting another camera on it. Fails if the window
  // is not open or another render system has claimed it.
  [[nodiscard]] WindowTarget & AcquireTarget( WindowID window );

  // Counts one camera fewer on the target, destroying it and releasing its window's claim if none is left.
  void ReleaseTarget( WindowTarget & target );

  // Destroys the target, then releases its window's claim.
  void DestroyTarget( WindowTarget & target );
};

// How to make one implementation of RenderSystem2D, by the name it is saved under. Windows is the window manager type
// the implementation needs (a platform's own, or a mock), so a factory takes it as it is and never casts.
template <class Windows>
struct RenderSystem2DChoice {
  // Makes the implementation, which reads its own saved options while it is constructed, as each does.
  using Factory = std::unique_ptr<RenderSystem2D> ( * )( EntityRegistry & registry, Windows & windows, ConfigManager & config );

  std::string_view name; // The saved choice: lower case and never translated, such as "sdl_gpu".
  Factory          create{ nullptr };
};

// The name the render system choice is saved under with the ConfigManager: config/graphics.ini under the default root.
// It does not clash with the implementations' own files, which are in the directory config/graphics/ (see
// GraphicsConfigName()): a name maps to one file, and "graphics" and "graphics.sdl_gpu" are different files.
inline constexpr std::string_view RENDER_SYSTEM_CONFIG_NAME = "graphics";

// The key the choice is saved under: the name of one of the choices.
inline constexpr std::string_view RENDER_SYSTEM_2D_KEY = "render_system_2d";

// What choosing a render system found: which choice to make, and what to report about how it was chosen.
struct RenderSystem2DSelection {
  size_t                   index{ 0 };
  std::vector<std::string> messages;
};

// Reads the saved name (RENDER_SYSTEM_2D_KEY in RENDER_SYSTEM_CONFIG_NAME) and picks the choice with that name. With
// nothing saved, or a name that is none of the choices, it picks the first, the default; an unknown name and problems
// reading the file are in the messages. The names are those of the choices, in order. Fails if there are none. The saved
// name is only read here: writing it will come with a menu to choose the render system.
[[nodiscard]] RenderSystem2DSelection SelectRenderSystem2D( std::span<const std::string_view> names, ConfigManager & config );

// Makes the 2D render system the user chose: the choice SelectRenderSystem2D() picks, with its messages reported through
// the system's TakeConfigMessages(). The choices are given explicitly by the platform layer (nothing registers itself at
// static initialisation). Fails if there are no choices. The registry, window manager and config manager must outlive
// the render system.
template <class Windows>
[[nodiscard]] std::unique_ptr<RenderSystem2D> FindRenderSystem2D( std::type_identity_t<std::span<const RenderSystem2DChoice<Windows>>> choices, EntityRegistry & registry, Windows & windows, ConfigManager & config ) {
  auto names = std::vector<std::string_view>{};
  for ( const RenderSystem2DChoice<Windows> & choice : choices )
    names.push_back( choice.name );

  RenderSystem2DSelection         selection = SelectRenderSystem2D( names, config );
  std::unique_ptr<RenderSystem2D> system    = choices[selection.index].create( registry, windows, config );
  for ( std::string & message : selection.messages )
    system->AddConfigMessage( std::move( message ) );
  return system;
}

}
