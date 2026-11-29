#include "skye/testing/MockRenderer2D.hpp"

#include "skye/OptionsConfig.hpp"
#include "skye/Util.hpp"

#include <utility>

namespace skye::testing {

MockRenderer2D::MockRenderer2D( std::span<const OptionDescriptor> options )
  : options_{ options } {}

MockRenderer2D::MockRenderer2D( ConfigManager & config, std::span<const OptionDescriptor> options )
  : options_{ options }
  , config_{ config.HandlerFor( gfx::GraphicsConfigName( BACKEND_ID ) ) } {
  configMessages_ = LoadOptions( options_, *config_ );
}

std::string_view MockRenderer2D::BackendID() const noexcept {
  return BACKEND_ID;
}

FakeOptions & MockRenderer2D::GetOptions() {
  return options_;
}

std::expected<void, std::string> MockRenderer2D::SaveConfig() {
  if ( !config_ ) return {};

  return SaveOptions( options_, *config_ );
}

std::expected<void, std::string> MockRenderer2D::RestoreDefaults() {
  if ( !config_ ) {
    ResetOptions( options_ );
    return {};
  }
  return RestoreDefaultOptions( options_, *config_ );
}

std::vector<std::string> MockRenderer2D::TakeConfigMessages() {
  return std::exchange( configMessages_, {} );
}

void MockRenderer2D::CreateMesh( gfx::MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  if ( mesh == 0 ) util::Fail( "Mesh ID 0 is never valid." );
  if ( meshes_.contains( mesh ) ) util::Fail( "Mesh {} already exists.", mesh );
  gfx::ValidateMeshGeometry( positions, indices );

  meshes_.emplace( mesh, Mesh{ .positions = { positions.begin(), positions.end() }, .indices = { indices.begin(), indices.end() } } );
}

void MockRenderer2D::DestroyMesh( gfx::MeshID mesh ) {
  if ( meshes_.erase( mesh ) == 0 ) util::Fail( "Mesh {} does not exist.", mesh );
}

void MockRenderer2D::BeginFrame() {
  if ( inFrame_ ) util::Fail( "BeginFrame() was called during a frame." );

  frames_.emplace_back();
  inFrame_ = true;
}

void MockRenderer2D::Render( WindowID window, const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) {
  if ( !inFrame_ ) util::Fail( "Render() was called outside a frame." );
  for ( const gfx::MeshInstance & instance : instances )
    if ( !meshes_.contains( instance.mesh ) ) util::Fail( "Render() was given an instance of mesh {}, which does not exist.", instance.mesh );

  frames_.back().push_back( RenderCall{ .window = window, .view = view, .instances = { instances.begin(), instances.end() }, .data = instances.data() } );
}

void MockRenderer2D::EndFrame() {
  if ( !inFrame_ ) util::Fail( "EndFrame() was called outside a frame." );

  inFrame_ = false;
}

size_t MockRenderer2D::MeshCount() const noexcept {
  return meshes_.size();
}

bool MockRenderer2D::HasMesh( gfx::MeshID mesh ) const {
  return meshes_.contains( mesh );
}

const MockRenderer2D::Mesh & MockRenderer2D::MeshOf( gfx::MeshID mesh ) const {
  const auto found = meshes_.find( mesh );
  if ( found == meshes_.end() ) util::Fail( "Mesh {} does not exist.", mesh );

  return found->second;
}

bool MockRenderer2D::InFrame() const noexcept {
  return inFrame_;
}

size_t MockRenderer2D::FrameCount() const noexcept {
  return inFrame_ ? frames_.size() - 1 : frames_.size();
}

std::span<const MockRenderer2D::RenderCall> MockRenderer2D::Frame( size_t frame ) const {
  if ( frame >= FrameCount() )
    util::Fail( "Frame {} has not ended: {} frames have.", frame, FrameCount() );

  return frames_[frame];
}

std::span<const MockRenderer2D::RenderCall> MockRenderer2D::LastFrame() const {
  if ( FrameCount() == 0 ) util::Fail( "No frame has ended." );

  return frames_[FrameCount() - 1];
}

}
