#include "skye/testing/MockRenderSystem2D.hpp"

#include "skye/OptionsConfig.hpp"
#include "skye/Util.hpp"

#include <algorithm>
#include <iterator>
#include <memory>
#include <utility>

namespace skye::testing {

MockRenderSystem2D::MockRenderSystem2D( EntityRegistry & registry, MockWindowManager & windows, std::span<const OptionDescriptor> options )
  : RenderSystem2D{ registry, windows }
  , options_{ options }
  , windows_{ windows } {}

MockRenderSystem2D::MockRenderSystem2D( EntityRegistry & registry, MockWindowManager & windows, ConfigManager & config, std::span<const OptionDescriptor> options )
  : RenderSystem2D{ registry, windows }
  , options_{ options }
  , config_{ config.HandlerFor( gfx::GraphicsConfigName( BACKEND_ID ) ) }
  , windows_{ windows } {
  configMessages_ = LoadOptions( options_, *config_ );
}

MockRenderSystem2D::~MockRenderSystem2D() {
  ReleaseResources();
  if ( leftovers_ != nullptr ) *leftovers_ = Leftovers{ .meshes = MeshCount(), .targets = TargetCount() };
}

void MockRenderSystem2D::ReportLeftoversTo( Leftovers & leftovers ) noexcept {
  leftovers_ = &leftovers;
}

std::string_view MockRenderSystem2D::BackendID() const noexcept {
  return BACKEND_ID;
}

FakeOptions & MockRenderSystem2D::GetOptions() {
  return options_;
}

std::expected<void, std::string> MockRenderSystem2D::SaveConfig() {
  if ( !config_ ) return {};

  return SaveOptions( options_, *config_ );
}

std::expected<void, std::string> MockRenderSystem2D::RestoreDefaults() {
  if ( !config_ ) {
    ResetOptions( options_ );
    return {};
  }
  return RestoreDefaultOptions( options_, *config_ );
}

std::vector<std::string> MockRenderSystem2D::TakeConfigMessages() {
  std::vector<std::string> messages = TakeAddedConfigMessages();
  std::ranges::move( std::exchange( configMessages_, {} ), std::back_inserter( messages ) );
  return messages;
}

void MockRenderSystem2D::UploadMesh( gfx::MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  if ( mesh == 0 ) util::Fail( "Mesh ID 0 is never valid." );
  if ( meshes_.contains( mesh ) ) util::Fail( "Mesh {} already exists.", mesh );
  gfx::ValidateMeshGeometry( positions, indices );

  meshes_.emplace( mesh, Mesh{ .positions = { positions.begin(), positions.end() }, .indices = { indices.begin(), indices.end() } } );
}

void MockRenderSystem2D::DiscardMesh( gfx::MeshID mesh ) {
  if ( meshes_.erase( mesh ) == 0 ) util::Fail( "Mesh {} does not exist.", mesh );
}

void MockRenderSystem2D::BeginFrame() {
  if ( inFrame_ ) util::Fail( "BeginFrame() was called during a frame." );

  frames_.emplace_back();
  inFrame_ = true;
}

std::unique_ptr<gfx::RenderTarget2D> MockRenderSystem2D::CreateWindowTarget( WindowID window ) {
  windows_.CheckID( window );

  ++targetsMade_;
  return std::make_unique<MockRenderTarget2D>( *this, window );
}

void MockRenderSystem2D::EndFrame() {
  if ( !inFrame_ ) util::Fail( "EndFrame() was called outside a frame." );

  inFrame_ = false;
}

size_t MockRenderSystem2D::MeshCount() const noexcept {
  return meshes_.size();
}

bool MockRenderSystem2D::HasMesh( gfx::MeshID mesh ) const {
  return meshes_.contains( mesh );
}

const MockRenderSystem2D::Mesh & MockRenderSystem2D::MeshOf( gfx::MeshID mesh ) const {
  const auto found = meshes_.find( mesh );
  if ( found == meshes_.end() ) util::Fail( "Mesh {} does not exist.", mesh );

  return found->second;
}

size_t MockRenderSystem2D::TargetCount() const noexcept {
  return targets_.size();
}

size_t MockRenderSystem2D::TargetsMade() const noexcept {
  return targetsMade_;
}

const MockRenderTarget2D * MockRenderSystem2D::TargetFor( WindowID window ) const {
  const auto found = std::ranges::find( targets_, window, &MockRenderTarget2D::Window );
  return found == targets_.end() ? nullptr : *found;
}

bool MockRenderSystem2D::InFrame() const noexcept {
  return inFrame_;
}

size_t MockRenderSystem2D::FrameCount() const noexcept {
  return inFrame_ ? frames_.size() - 1 : frames_.size();
}

std::span<const MockRenderSystem2D::RenderCall> MockRenderSystem2D::Frame( size_t frame ) const {
  if ( frame >= FrameCount() )
    util::Fail( "Frame {} has not ended: {} frames have.", frame, FrameCount() );

  return frames_[frame];
}

std::span<const MockRenderSystem2D::RenderCall> MockRenderSystem2D::LastFrame() const {
  if ( FrameCount() == 0 ) util::Fail( "No frame has ended." );

  return frames_[FrameCount() - 1];
}

MockRenderTarget2D::MockRenderTarget2D( MockRenderSystem2D & device, WindowID window )
  : device_{ device }
  , window_{ window } {
  device_.targets_.push_back( this );
}

MockRenderTarget2D::~MockRenderTarget2D() {
  std::erase( device_.targets_, this );
}

void MockRenderTarget2D::Render( const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) {
  if ( !device_.inFrame_ ) util::Fail( "Render() was called outside a frame." );
  for ( const gfx::MeshInstance & instance : instances )
    if ( !device_.meshes_.contains( instance.mesh ) ) util::Fail( "Render() was given an instance of mesh {}, which does not exist.", instance.mesh );

  const auto call = MockRenderCall{ .window = window_, .view = view, .instances = { instances.begin(), instances.end() }, .data = instances.data() };
  device_.frames_.back().push_back( call );
  calls_.push_back( call );
}

WindowID MockRenderTarget2D::Window() const noexcept {
  return window_;
}

std::span<const MockRenderCall> MockRenderTarget2D::Calls() const noexcept {
  return calls_;
}

}
