#include "skye/gfx/RenderSystem2D.hpp"

#include "skye/MenuText.hpp"
#include "skye/Util.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <utility>

namespace skye::gfx {

namespace {

constexpr std::string_view GRAPHICS_CONFIG_PREFIX = "graphics";
constexpr size_t           INDICES_PER_TRIANGLE   = 3;

}

std::string GraphicsConfigName( std::string_view backendID ) {
  return std::string{ GRAPHICS_CONFIG_PREFIX } + MENU_GROUP_SEPARATOR + std::string{ backendID };
}

void ValidateMeshGeometry( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  if ( positions.empty() ) util::Fail( "A mesh needs at least one vertex." );
  if ( indices.empty() || indices.size() % INDICES_PER_TRIANGLE != 0 )
    util::Fail( "A mesh needs a non-zero multiple of 3 indices (whole triangles), not {}.", indices.size() );

  for ( size_t i = 0; i < indices.size(); ++i )
    if ( indices[i] >= positions.size() )
      util::Fail( "Index {} is {}, past the mesh's {} vertices.", i, indices[i], positions.size() );
}

RenderSystem2D::RenderSystem2D( EntityRegistry & registry, window::WindowManager & windows )
  : registry_{ registry }
  , windows_{ windows }
  , transforms_{ registry }
  , meshComponents_{ registry }
  , cameras_{ registry, [this]( EntityID entity, Camera2D & ) { ReleaseCameraTarget( entity ); } } {}

// Nothing to do: implementations have called ReleaseResources(), which the hooks it needs could not be called from here.
RenderSystem2D::~RenderSystem2D() = default;

void RenderSystem2D::ReleaseResources() {
  // Targets go first, while their windows are still open, then the backend's meshes are given back rather than left
  // behind under IDs nothing owns.
  cameraTargets_.clear();
  for ( const std::unique_ptr<WindowTarget> & target : targets_ )
    DestroyTarget( *target );
  targets_.clear();

  for ( MeshID & mesh : liveMeshes_ ) {
    if ( mesh == 0 ) continue;

    DiscardMesh( mesh );
    meshIDs_.DestroyID( mesh );
    mesh = 0;
  }
}

void RenderSystem2D::AddConfigMessage( std::string message ) {
  addedMessages_.push_back( std::move( message ) );
}

std::vector<std::string> RenderSystem2D::TakeAddedConfigMessages() {
  return std::exchange( addedMessages_, {} );
}

MeshID RenderSystem2D::CreateMesh( std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  ValidateMeshGeometry( positions, indices );

  const MeshID mesh = meshIDs_.CreateID();
  try {
    UploadMesh( mesh, positions, indices );
  } catch ( ... ) {
    meshIDs_.DestroyID( mesh );
    throw;
  }

  const size_t index = MeshIDAllocator::IndexOf( mesh );
  if ( index >= liveMeshes_.size() ) liveMeshes_.resize( index + 1, 0 );
  liveMeshes_[index] = mesh;
  return mesh;
}

void RenderSystem2D::DestroyMesh( MeshID mesh ) {
  CheckID( mesh );
  DiscardMesh( mesh );
  meshIDs_.DestroyID( mesh );
  liveMeshes_[MeshIDAllocator::IndexOf( mesh )] = 0;
}

bool RenderSystem2D::IsMeshAlive( MeshID mesh ) const noexcept {
  return meshIDs_.IsAlive( mesh );
}

void RenderSystem2D::Render() {
  GatherInstances();
  GatherCameras();

  BeginFrame();
  for ( const SortedCamera & entry : frameCameras_ ) {
    const Camera2D & camera = entry.camera;
    entry.target->Render( View2D{ .position = camera.position, .zoom = camera.zoom, .clearColour = camera.clearColour }, std::span<const MeshInstance>{ instances_ } );
  }
  EndFrame();
}

void RenderSystem2D::GatherInstances() {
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

void RenderSystem2D::GatherCameras() {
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

void RenderSystem2D::AddCamera( EntityID entity, Camera2D camera ) {
  const WindowID window = camera.window;
  cameras_.Create( entity, std::move( camera ) );
  try {
    SetCameraTarget( entity, window );
  } catch ( ... ) {
    cameras_.Destroy( entity );
    throw;
  }
}

void RenderSystem2D::RemoveCamera( EntityID entity ) {
  cameras_.Destroy( entity );
  ReleaseCameraTarget( entity );
}

void RenderSystem2D::SetCameraTarget( EntityID entity, WindowID window ) {
  const size_t index = EntityRegistry::IndexOf( entity );
  if ( index >= cameraTargets_.size() ) cameraTargets_.resize( index + 1 );

  // Acquired before the old one is let go, so a failure leaves the camera as it was.
  WindowTarget & target   = AcquireTarget( window );
  WindowTarget * previous = std::exchange( cameraTargets_[index].target, &target );
  cameraTargets_[index].window = window;
  if ( previous != nullptr ) ReleaseTarget( *previous );
}

void RenderSystem2D::ReleaseCameraTarget( EntityID entity ) {
  const size_t index = EntityRegistry::IndexOf( entity );
  if ( index >= cameraTargets_.size() || cameraTargets_[index].target == nullptr ) return;

  ReleaseTarget( *std::exchange( cameraTargets_[index].target, nullptr ) );
  cameraTargets_[index].window = 0;
}

RenderSystem2D::WindowTarget & RenderSystem2D::AcquireTarget( WindowID window ) {
  auto found = std::ranges::find( targets_, window, []( const std::unique_ptr<WindowTarget> & entry ) { return entry->window; } );
  if ( found == targets_.end() ) {
    // Claimed first, so a window that is not open or is drawn by another render system fails before a target is made.
    windows_.ClaimWindow( window, this );
    try {
      auto entry = std::make_unique<WindowTarget>( WindowTarget{ .window = window, .target = CreateWindowTarget( window ) } );
      found      = targets_.insert( targets_.end(), std::move( entry ) );
    } catch ( ... ) {
      windows_.ReleaseWindow( window, this );
      throw;
    }
  }

  ++( *found )->cameras;
  return **found;
}

void RenderSystem2D::ReleaseTarget( WindowTarget & target ) {
  if ( --target.cameras > 0 ) return;

  DestroyTarget( target );
  std::erase_if( targets_, [&target]( const std::unique_ptr<WindowTarget> & entry ) { return entry.get() == &target; } );
}

void RenderSystem2D::DestroyTarget( WindowTarget & target ) {
  target.target.reset();
  windows_.ReleaseWindow( target.window, this );
}

std::unique_ptr<RenderSystem2D> FindRenderSystem2D( std::span<const RenderSystem2DChoice> choices, EntityRegistry & registry, window::WindowManager & windows, ConfigManager & config ) {
  if ( choices.empty() ) util::Fail( "There is no render system to choose from." );

  // Read and let go of at once, so the name is free for the menu that will write the choice.
  auto                       messages = std::vector<std::string>{};
  std::optional<std::string> saved;
  {
    const ConfigHandler handler = config.HandlerFor( RENDER_SYSTEM_CONFIG_NAME );
    messages.assign( handler.Problems().begin(), handler.Problems().end() );
    for ( const ConfigPair & pair : handler.Pairs() )
      if ( pair.key == RENDER_SYSTEM_2D_KEY ) saved = pair.value;
  }

  const auto found = saved ? std::ranges::find( choices, *saved, &RenderSystem2DChoice::name ) : choices.end();
  if ( saved && found == choices.end() )
    messages.push_back( std::format( "Saved render system '{}': '{}' is not available, using '{}'.", RENDER_SYSTEM_CONFIG_NAME, *saved, choices.front().name ) );

  const RenderSystem2DChoice &    choice = found == choices.end() ? choices.front() : *found;
  std::unique_ptr<RenderSystem2D> system = choice.create( registry, windows, config );
  for ( std::string & message : messages )
    system->AddConfigMessage( std::move( message ) );
  return system;
}

}
