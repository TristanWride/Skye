#include "skye/gfx/RenderSystem.hpp"

#include "skye/Util.hpp"

#include <algorithm>
#include <cstddef>

namespace skye::gfx {

RenderSystem::RenderSystem( EntityRegistry & registry, Renderer2D & renderer, const window::WindowManager & windows )
  : registry_{ registry }
  , renderer_{ renderer }
  , windows_{ windows }
  , transforms_{ registry }
  , meshComponents_{ registry }
  , cameras_{ registry } {}

RenderSystem::~RenderSystem() {
  // The renderer outlives the system, so its meshes are given back rather than left behind under IDs nothing owns.
  for ( const MeshID mesh : liveMeshes_ )
    if ( mesh != 0 ) renderer_.DestroyMesh( mesh );
}

Renderer2D & RenderSystem::Renderer() noexcept {
  return renderer_;
}

MeshID RenderSystem::CreateMesh( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  ValidateMeshGeometry( positions, indices );

  const MeshID mesh = meshIDs_.CreateID();
  try {
    renderer_.CreateMesh( mesh, positions, indices );
  } catch ( ... ) {
    meshIDs_.DestroyID( mesh );
    throw;
  }

  const size_t index = MeshIDAllocator::IndexOf( mesh );
  if ( index >= liveMeshes_.size() ) liveMeshes_.resize( index + 1, 0 );
  liveMeshes_[index] = mesh;
  return mesh;
}

void RenderSystem::DestroyMesh( MeshID mesh ) {
  if ( !meshIDs_.IsAlive( mesh ) )
    util::Fail( "Mesh {} is not alive: it was never created, was destroyed, or the ID is stale.", mesh );

  renderer_.DestroyMesh( mesh );
  meshIDs_.DestroyID( mesh );
  liveMeshes_[MeshIDAllocator::IndexOf( mesh )] = 0;
}

bool RenderSystem::IsMeshAlive( MeshID mesh ) const noexcept {
  return meshIDs_.IsAlive( mesh );
}

void RenderSystem::Render() {
  GatherInstances();
  GatherCameras();

  renderer_.BeginFrame();
  for ( const SortedCamera & entry : frameCameras_ ) {
    const Camera2D & camera = entry.camera;
    renderer_.Render( camera.window, View2D{ .position = camera.position, .zoom = camera.zoom, .clearColour = camera.clearColour }, std::span<const MeshInstance>{ instances_ } );
  }
  renderer_.EndFrame();
}

void RenderSystem::GatherInstances() {
  sorted_.clear();
  for ( const auto & [entity, transformID, meshComponentID] : registry_.View<Transform2D, Mesh2D>() ) {
    const Mesh2D & component = meshComponents_.Get( meshComponentID );
    // A destroyed mesh's entities are skipped rather than failing, so a game may destroy a mesh before its users.
    if ( !meshIDs_.IsAlive( component.mesh ) ) continue;

    const Transform2D & transform = transforms_.Get( transformID );
    sorted_.push_back( SortedInstance{
      .layer    = component.layer,
      .index    = EntityRegistry::IndexOf( entity ),
      .instance = MeshInstance{ .position = transform.position, .scale = transform.scale, .colour = component.colour, .rotation = transform.rotation, .mesh = component.mesh },
    } );
  }

  // Indices are unique among live entities, so the order is total and the same every frame.
  std::ranges::sort( sorted_, []( const SortedInstance & a, const SortedInstance & b ) {
    return a.layer != b.layer ? a.layer < b.layer : a.index < b.index;
  } );

  instances_.clear();
  for ( const SortedInstance & entry : sorted_ )
    instances_.push_back( entry.instance );
}

void RenderSystem::GatherCameras() {
  frameCameras_.clear();
  for ( const auto & [entity, cameraID] : registry_.View<Camera2D>() ) {
    const Camera2D & camera = cameras_.Get( cameraID );
    if ( windows_.IsOpen( camera.window ) )
      frameCameras_.push_back( SortedCamera{ .index = EntityRegistry::IndexOf( entity ), .camera = camera } );
  }

  std::ranges::sort( frameCameras_, {}, &SortedCamera::index );
}

}
