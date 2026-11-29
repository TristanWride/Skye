#pragma once

#include "skye/ComponentStorage.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/GraphicsDevice2D.hpp"
#include "skye/gfx/RenderTarget2D.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace skye::gfx {

// The component types RenderSystem stores.
template <class T>
concept RenderComponent = std::same_as<T, Transform2D> || std::same_as<T, Mesh2D> || std::same_as<T, Camera2D>;

// Draws the 2D world: owns every mesh and every Transform2D, Mesh2D and Camera2D component, and once per frame turns
// them into mesh instances for a GraphicsDevice2D. Games draw only by giving entities these components; there are no
// immediate draw calls.
//
// Meshes are made once with CreateMesh(), which hands the geometry to the device, and referenced from Mesh2D
// components by MeshID. Destroying a mesh while entities still reference it is a bug: Render() fails for them (in
// debug builds, where IDs are generational, so a later mesh reusing the slot is caught too).
//
// Each window with cameras has one RenderTarget2D, owned here: made when the first camera for the window is added and
// destroyed when the last camera for it is removed (or its entity destroyed), so a game just opens a window and adds a
// Camera2D. A camera remembers its target, so Render() compares the camera's window with the one it remembers (one
// integer compare) and looks a target up only when they differ: a game that changed Camera2D::window to retarget the
// camera. The old window's target is released then, in the next Render(), so after retargeting a camera render a frame
// before closing the window it left. Closing a window that still has a target (so a camera) is a bug: the window
// manager fails (the SDL one does, always). So retarget or destroy a camera before closing its window. A camera is
// never skipped for its window.
//
// Each Render():
// 1. Gathers every entity with both a Transform2D and a Mesh2D of a live mesh into one contiguous array of
//    MeshInstance values, sorted by layer (lowest first) and, within a layer, by entity index, so the order is
//    deterministic. The array's capacity is kept from frame to frame. This order is the draw order for opaque and
//    translucent instances alike: the device draws opaque ones out of order but keeps the later ones on top (see
//    RenderTarget2D), so it is also the depth order, however sparse the layer values are.
// 2. For each Camera2D, in entity index order, hands its view and every instance to the camera's target, which draws
//    them in one go. Windows with no camera are not rendered.
// The components are stored in ComponentStorages registered with the registry, so EntityRegistry::DestroyEntity()
// removes them. The registry and device must outlive the system, which destroys its targets (so windows must outlive
// it too).
// Not thread-safe.
class RenderSystem {
private:
  // An instance with what it is sorted by.
  struct SortedInstance {
    int32_t      layer = 0;
    EntityID     index = 0;
    MeshInstance instance;
  };

  struct SortedCamera {
    EntityID         index = 0;
    Camera2D         camera;
    RenderTarget2D * target = nullptr;
  };

  // A window's target, and how many cameras use it.
  struct WindowTarget {
    WindowID                        window = 0;
    std::unique_ptr<RenderTarget2D> target;
    size_t                          cameras = 0;
  };

  // The target a camera uses: the window it was made for, and the target. Cold, by entity index, next to cameras_.
  struct CameraTarget {
    WindowID       window = 0;
    WindowTarget * target = nullptr; // Null if the entity has no camera.
  };

private:
  EntityRegistry &              registry_;
  GraphicsDevice2D &            device_;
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

public:
  // Registers the component types with the registry. Fails if another system has registered any of them.
  explicit RenderSystem( EntityRegistry & registry, GraphicsDevice2D & device );

  // Neither copyable nor movable: the registry's release callbacks point at this system's storages.
  RenderSystem( const RenderSystem & )             = delete;
  RenderSystem & operator=( const RenderSystem & ) = delete;
  RenderSystem( RenderSystem && )                  = delete;
  RenderSystem & operator=( RenderSystem && )      = delete;

  // Destroys every render target, then every mesh still alive in the device.
  ~RenderSystem();

  // Returns the device, for options menus: its options (GraphicsDevice2D::GetOptions()) and saved config (SaveConfig(),
  // RestoreDefaults()). Meshes, targets and frames are this system's: code using the device must not create meshes or
  // targets, or draw.
  [[nodiscard]] GraphicsDevice2D & Device() noexcept;

  // Creates a mesh from its vertices' positions (in the mesh's local space, y-up) and triangles (each three indices into
  // the vertices), and hands it to the device. Triangles must wind counter-clockwise: back faces (clockwise ones)
  // are culled. An instance mirrored by its Transform2D's scale (one negative component) still shows its front faces.
  // A unit rectangle is positions ( -0.5, -0.5 ), ( 0.5, -0.5 ), ( -0.5, 0.5 ), ( 0.5, 0.5 ) with indices 0, 1, 2, 2, 1,
  // 3. The spans need only stay valid during the call. Fails if there are no vertices, the index count is 0 or not a
  // multiple of 3, or an index is out of range.
  [[nodiscard]] MeshID CreateMesh( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices );

  // Destroys a mesh. Entities must stop referencing it first: Render() fails for an entity whose Mesh2D names a
  // destroyed mesh (in debug builds). Fails if the mesh is not alive (never created, already destroyed, or a stale ID).
  void DestroyMesh( MeshID mesh );

  // Fails if the mesh ID is dead or stale. Does nothing in builds without generations (see ID_GENERATIONS), where
  // Render() still fails for a destroyed mesh, in the device. A debug check only: never branch on it or rely on it
  // for behaviour.
  constexpr void CheckID( MeshID mesh ) const {
    meshIDs_.CheckID( mesh );
  }

  // Returns whether the mesh is alive: created and not yet destroyed. Without generations (release builds) a destroyed
  // mesh's reused ID looks alive, so use it to answer a question, never to decide whether to draw.
  [[nodiscard]] bool IsMeshAlive( MeshID mesh ) const noexcept;

  // Gives the entity a T component. A camera also gets its window's target, made if the window has none yet. Fails if
  // the entity is not alive or already has a T, or (for a camera) if the window is not open.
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

  // Returns the window's target, made if new, counting another camera on it. Fails if the window is not open.
  [[nodiscard]] WindowTarget & AcquireTarget( WindowID window );

  // Counts one camera fewer on the target, destroying it if none is left.
  void ReleaseTarget( WindowTarget & target );
};

}
