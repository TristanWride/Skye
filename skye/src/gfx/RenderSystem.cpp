#include "skye/gfx/RenderSystem.hpp"

#include <algorithm>
#include <span>

namespace skye::gfx {

RenderSystem::RenderSystem( EntityRegistry & registry, Renderer2D & renderer, const window::WindowManager & windows )
  : registry_{ registry }
  , renderer_{ renderer }
  , windows_{ windows }
  , transforms_{ registry }
  , rects_{ registry }
  , cameras_{ registry } {}

void RenderSystem::Render() {
  GatherQuads();
  GatherCameras();

  renderer_.BeginFrame();
  for ( const SortedCamera & entry : frameCameras_ ) {
    const Camera2D & camera = entry.camera;
    renderer_.Render( camera.window, View2D{ .position = camera.position, .zoom = camera.zoom, .clearColour = camera.clearColour }, std::span<const QuadInstance>{ quads_ } );
  }
  renderer_.EndFrame();
}

void RenderSystem::GatherQuads() {
  sorted_.clear();
  for ( const auto & [entity, transformID, rectID] : registry_.View<Transform2D, ColourRect>() ) {
    const Transform2D & transform = transforms_.Get( transformID );
    const ColourRect &  rect      = rects_.Get( rectID );
    sorted_.push_back( SortedQuad{
      .layer = rect.layer,
      .index = EntityRegistry::IndexOf( entity ),
      .quad  = QuadInstance{ .position = transform.position, .size = rect.size, .colour = rect.colour, .rotation = transform.rotation },
    } );
  }

  // Indices are unique among live entities, so the order is total and the same every frame.
  std::ranges::sort( sorted_, []( const SortedQuad & a, const SortedQuad & b ) {
    return a.layer != b.layer ? a.layer < b.layer : a.index < b.index;
  } );

  quads_.clear();
  for ( const SortedQuad & entry : sorted_ )
    quads_.push_back( entry.quad );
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
