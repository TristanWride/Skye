#include "skye/gfx/RenderSystem.hpp"

#include "skye/Util.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <utility>

namespace skye::gfx {

RenderSystem::RenderSystem( EntityRegistry & registry, GraphicsDevice2D & device )
  : registry_{ registry }
  , device_{ device }
  , transforms_{ registry }
  , meshComponents_{ registry }
  , cameras_{ registry, [this]( EntityID entity, Camera2D & ) { ReleaseCameraTarget( entity ); } } {}

RenderSystem::~RenderSystem() {
  // Targets go first, while their windows are still open, then the device's meshes are given back rather than left
  // behind under IDs nothing owns.
  cameraTargets_.clear();
  targets_.clear();
  for ( const MeshID mesh : liveMeshes_ )
    if ( mesh != 0 ) device_.DestroyMesh( mesh );
}

GraphicsDevice2D & RenderSystem::Device() noexcept {
  return device_;
}

MeshID RenderSystem::CreateMesh( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  ValidateMeshGeometry( positions, indices );

  const MeshID mesh = meshIDs_.CreateID();
  try {
    device_.CreateMesh( mesh, positions, indices );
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
  CheckID( mesh );
  device_.DestroyMesh( mesh );
  meshIDs_.DestroyID( mesh );
  liveMeshes_[MeshIDAllocator::IndexOf( mesh )] = 0;
}

bool RenderSystem::IsMeshAlive( MeshID mesh ) const noexcept {
  return meshIDs_.IsAlive( mesh );
}

void RenderSystem::Render() {
  GatherInstances();
  GatherCameras();

  device_.BeginFrame();
  for ( const SortedCamera & entry : frameCameras_ ) {
    const Camera2D & camera = entry.camera;
    entry.target->Render( View2D{ .position = camera.position, .zoom = camera.zoom, .clearColour = camera.clearColour }, std::span<const MeshInstance>{ instances_ } );
  }
  device_.EndFrame();
}

void RenderSystem::GatherInstances() {
  sorted_.clear();
  for ( const auto & [entity, transformID, meshComponentID] : registry_.View<Transform2D, Mesh2D>() ) {
    const Mesh2D & component = meshComponents_.Get( meshComponentID );
    // An entity naming a destroyed or stale mesh is a bug.
    CheckID( component.mesh );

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
    const EntityID   index  = EntityRegistry::IndexOf( entity );

    // The steady state: the camera still has the window its target was found for. Only a retargeted camera looks up.
    if ( camera.window != cameraTargets_[index].window ) SetCameraTarget( entity, camera.window );
    frameCameras_.push_back( SortedCamera{ .index = index, .camera = camera, .target = cameraTargets_[index].target->target.get() } );
  }

  std::ranges::sort( frameCameras_, {}, &SortedCamera::index );
}

void RenderSystem::AddCamera( EntityID entity, Camera2D camera ) {
  const WindowID window = camera.window;
  cameras_.Create( entity, std::move( camera ) );
  try {
    SetCameraTarget( entity, window );
  } catch ( ... ) {
    cameras_.Destroy( entity );
    throw;
  }
}

void RenderSystem::RemoveCamera( EntityID entity ) {
  cameras_.Destroy( entity );
  ReleaseCameraTarget( entity );
}

void RenderSystem::SetCameraTarget( EntityID entity, WindowID window ) {
  const size_t index = EntityRegistry::IndexOf( entity );
  if ( index >= cameraTargets_.size() ) cameraTargets_.resize( index + 1 );

  // Acquired before the old one is let go, so a failure leaves the camera as it was.
  WindowTarget & target   = AcquireTarget( window );
  WindowTarget * previous = std::exchange( cameraTargets_[index].target, &target );
  cameraTargets_[index].window = window;
  if ( previous != nullptr ) ReleaseTarget( *previous );
}

void RenderSystem::ReleaseCameraTarget( EntityID entity ) {
  const size_t index = EntityRegistry::IndexOf( entity );
  if ( index >= cameraTargets_.size() || cameraTargets_[index].target == nullptr ) return;

  ReleaseTarget( *std::exchange( cameraTargets_[index].target, nullptr ) );
  cameraTargets_[index].window = 0;
}

RenderSystem::WindowTarget & RenderSystem::AcquireTarget( WindowID window ) {
  auto found = std::ranges::find( targets_, window, []( const std::unique_ptr<WindowTarget> & entry ) { return entry->window; } );
  if ( found == targets_.end() ) {
    auto entry = std::make_unique<WindowTarget>( WindowTarget{ .window = window, .target = device_.CreateWindowTarget( window ) } );
    found      = targets_.insert( targets_.end(), std::move( entry ) );
  }

  ++( *found )->cameras;
  return **found;
}

void RenderSystem::ReleaseTarget( WindowTarget & target ) {
  if ( --target.cameras > 0 ) return;

  std::erase_if( targets_, [&target]( const std::unique_ptr<WindowTarget> & entry ) { return entry.get() == &target; } );
}

}
