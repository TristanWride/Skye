#pragma once

#include "skye/ComponentStorage.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/Renderer2D.hpp"
#include "skye/window/WindowManager.hpp"

#include <array>
#include <concepts>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace skye::gfx {

// The component types RenderSystem stores.
template <class T>
concept RenderComponent = std::same_as<T, Transform2D> || std::same_as<T, Mesh2D> || std::same_as<T, Camera2D>;

// Draws the 2D world: owns every mesh and every Transform2D, Mesh2D and Camera2D component, and once per frame turns
// them into mesh instances for a Renderer2D. Games draw only by giving entities these components; there are no
// immediate draw calls.
//
// Meshes are made once with CreateMesh(), which hands the geometry to the renderer, and referenced from Mesh2D
// components by MeshID. Destroying a mesh while entities still reference it is a bug: Render() fails for them (in
// debug builds, where IDs are generational, so a later mesh reusing the slot is caught too).
//
// Each Render():
// 1. Gathers every entity with both a Transform2D and a Mesh2D of a live mesh into one contiguous array of
//    MeshInstance values, sorted by layer (lowest first) and, within a layer, by entity index, so the order is
//    deterministic. The array's capacity is kept from frame to frame. This order is the draw order for opaque and
//    translucent instances alike: the renderer draws opaque ones out of order but keeps the later ones on top (see
//    Renderer2D), so it is also the depth order, however sparse the layer values are.
// 2. For each Camera2D whose window is open, in entity index order, hands the camera's window, view and every instance
//    to the renderer, which draws them in one go. Cameras of windows that are closed (or 0) are skipped, and windows
//    with no camera are not rendered. The skip asks the window manager whether the ID is open, which without
//    generations (release builds) cannot tell a closed window from a new one in its slot: destroy or retarget a camera
//    before closing its window.
// The components are stored in ComponentStorages registered with the registry, so EntityRegistry::DestroyEntity()
// removes them. The registry, renderer and window manager must outlive the system.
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
    EntityID index = 0;
    Camera2D camera;
  };

private:
  EntityRegistry &              registry_;
  Renderer2D &                  renderer_;
  const window::WindowManager & windows_;
  ComponentStorage<Transform2D> transforms_;
  ComponentStorage<Mesh2D>      meshComponents_;
  ComponentStorage<Camera2D>    cameras_;
  MeshIDAllocator               meshIDs_{ 1 }; // 0 is reserved as never valid.
  std::vector<MeshID>           liveMeshes_;   // By MeshID index: the live ID in that slot, or 0.
  std::vector<SortedInstance>   sorted_;       // Kept between frames for its capacity.
  std::vector<MeshInstance>     instances_;    // Kept between frames for its capacity.
  std::vector<SortedCamera>     frameCameras_;

public:
  // Registers the component types with the registry. Fails if another system has registered any of them.
  explicit RenderSystem( EntityRegistry & registry, Renderer2D & renderer, const window::WindowManager & windows );

  // Neither copyable nor movable: the registry's release callbacks point at this system's storages.
  RenderSystem( const RenderSystem & )             = delete;
  RenderSystem & operator=( const RenderSystem & ) = delete;
  RenderSystem( RenderSystem && )                  = delete;
  RenderSystem & operator=( RenderSystem && )      = delete;

  // Destroys every mesh still alive in the renderer.
  ~RenderSystem();

  // Returns the renderer, for options menus: its options (Renderer2D::GetOptions()) and saved config (SaveConfig(),
  // RestoreDefaults()). Meshes and frames are this system's: code using the renderer must not create meshes or draw.
  [[nodiscard]] Renderer2D & Renderer() noexcept;

  // Creates a mesh from its vertices' positions (in the mesh's local space, y-up) and triangles (each three indices into
  // the vertices), and hands it to the renderer. Triangles must wind counter-clockwise: back faces (clockwise ones)
  // are culled. An instance mirrored by its Transform2D's scale (one negative component) still shows its front faces.
  // A unit rectangle is positions ( -0.5, -0.5 ), ( 0.5, -0.5 ), ( -0.5, 0.5 ), ( 0.5, 0.5 ) with indices 0, 1, 2, 2, 1,
  // 3. The spans need only stay valid during the call. Fails if there are no vertices, the index count is 0 or not a
  // multiple of 3, or an index is out of range.
  [[nodiscard]] MeshID CreateMesh( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices );

  // Destroys a mesh. Entities must stop referencing it first: Render() fails for an entity whose Mesh2D names a
  // destroyed mesh (in debug builds). Fails if the mesh is not alive (never created, already destroyed, or a stale ID).
  void DestroyMesh( MeshID mesh );

  // Fails if the mesh ID is dead or stale. Does nothing in builds without generations (see ID_GENERATIONS), where
  // Render() still fails for a destroyed mesh, in the renderer. A debug check only: never branch on it or rely on it
  // for behaviour.
  constexpr void CheckID( MeshID mesh ) const {
    meshIDs_.CheckID( mesh );
  }

  // Returns whether the mesh is alive: created and not yet destroyed. Without generations (release builds) a destroyed
  // mesh's reused ID looks alive, so use it to answer a question, never to decide whether to draw.
  [[nodiscard]] bool IsMeshAlive( MeshID mesh ) const noexcept;

  // Gives the entity a T component. Fails if the entity is not alive or already has a T.
  template <RenderComponent T>
  void AddComponent( EntityID entity, T component ) {
    StorageOf<T>( *this ).Create( entity, std::move( component ) );
  }

  // Removes the entity's T component. Fails if it has none.
  template <RenderComponent T>
  void RemoveComponent( EntityID entity ) {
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

  // Fills frameCameras_ with every camera whose window is open, in entity index order.
  void GatherCameras();
};

}
