#pragma once

#include "skye/ComponentStorage.hpp"
#include "skye/Entity.hpp"
#include "skye/EntityID.hpp"
#include "skye/gfx/Components2D.hpp"
#include "skye/gfx/Renderer2D.hpp"
#include "skye/window/WindowManager.hpp"

#include <concepts>
#include <cstdint>
#include <tuple>
#include <utility>
#include <vector>

namespace skye::gfx {

// The component types RenderSystem stores.
template <class T>
concept RenderComponent = std::same_as<T, Transform2D> || std::same_as<T, ColourRect> || std::same_as<T, Camera2D>;

// Draws the 2D world: owns every Transform2D, ColourRect and Camera2D component, and once per frame turns them into
// quads for a Renderer2D. Games draw only by giving entities these components; there are no immediate draw calls.
//
// Each Render():
// 1. Gathers every entity with both a Transform2D and a ColourRect into one contiguous array of QuadInstance values,
//    sorted by layer (lowest first) and, within a layer, by entity index, so the order is deterministic. The array's
//    capacity is kept from frame to frame.
// 2. For each Camera2D whose window is open, in entity index order, hands the camera's window, view and every quad to
//    the renderer, which draws them in one go. Cameras of windows that are closed (or 0) are skipped, and windows with
//    no camera are not rendered.
// The components are stored in ComponentStorages registered with the registry, so EntityRegistry::DestroyEntity()
// removes them. The registry, renderer and window manager must outlive the system.
// Not thread-safe.
class RenderSystem {
private:
  // A quad with what it is sorted by.
  struct SortedQuad {
    int32_t      layer = 0;
    EntityID     index = 0;
    QuadInstance quad;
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
  ComponentStorage<ColourRect>  rects_;
  ComponentStorage<Camera2D>    cameras_;
  std::vector<SortedQuad>       sorted_; // Kept between frames for its capacity.
  std::vector<QuadInstance>     quads_;  // Kept between frames for its capacity.
  std::vector<SortedCamera>     frameCameras_;

public:
  // Registers the component types with the registry. Fails if another system has registered any of them.
  explicit RenderSystem( EntityRegistry & registry, Renderer2D & renderer, const window::WindowManager & windows );

  // Neither copyable nor movable: the registry's release callbacks point at this system's storages.
  RenderSystem( const RenderSystem & )             = delete;
  RenderSystem & operator=( const RenderSystem & ) = delete;
  RenderSystem( RenderSystem && )                  = delete;
  RenderSystem & operator=( RenderSystem && )      = delete;

  // Gives the entity a T component. Fails if the entity is not alive or already has a T.
  template <RenderComponent T>
  void AddComponent( EntityID entity, T component ) {
    std::ignore = StorageOf<T>( *this ).Create( entity, std::move( component ) );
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
    else if constexpr ( std::same_as<T, ColourRect> )
      return self.rects_;
    else
      return self.cameras_;
  }

  // Fills quads_ with every drawable entity's quad, in draw order.
  void GatherQuads();

  // Fills frameCameras_ with every camera whose window is open, in entity index order.
  void GatherCameras();
};

}
