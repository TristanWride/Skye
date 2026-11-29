#include "skye/testing/MockGraphicsDevice2D.hpp"

#include "skye/OptionsConfig.hpp"
#include "skye/Util.hpp"

#include <algorithm>
#include <memory>
#include <utility>

namespace skye::testing {

MockGraphicsDevice2D::MockGraphicsDevice2D( std::span<const OptionDescriptor> options )
  : options_{ options } {}

MockGraphicsDevice2D::MockGraphicsDevice2D( ConfigManager & config, std::span<const OptionDescriptor> options )
  : options_{ options }
  , config_{ config.HandlerFor( gfx::GraphicsConfigName( BACKEND_ID ) ) } {
  configMessages_ = LoadOptions( options_, *config_ );
}

MockGraphicsDevice2D::~MockGraphicsDevice2D() {
  if ( windows_ != nullptr ) windows_->RemoveObserver( *this );
}

void MockGraphicsDevice2D::ObserveWindows( MockWindowManager & windows ) {
  if ( windows_ != nullptr ) util::Fail( "The device already observes windows." );

  windows_ = &windows;
  windows_->AddObserver( *this );
}

void MockGraphicsDevice2D::OnWindowClosing( WindowID window ) {
  if ( TargetFor( window ) != nullptr )
    util::Fail( "Window {} was closed while it still has a render target.", window );
}

std::string_view MockGraphicsDevice2D::BackendID() const noexcept {
  return BACKEND_ID;
}

FakeOptions & MockGraphicsDevice2D::GetOptions() {
  return options_;
}

std::expected<void, std::string> MockGraphicsDevice2D::SaveConfig() {
  if ( !config_ ) return {};

  return SaveOptions( options_, *config_ );
}

std::expected<void, std::string> MockGraphicsDevice2D::RestoreDefaults() {
  if ( !config_ ) {
    ResetOptions( options_ );
    return {};
  }
  return RestoreDefaultOptions( options_, *config_ );
}

std::vector<std::string> MockGraphicsDevice2D::TakeConfigMessages() {
  return std::exchange( configMessages_, {} );
}

void MockGraphicsDevice2D::CreateMesh( gfx::MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) {
  if ( mesh == 0 ) util::Fail( "Mesh ID 0 is never valid." );
  if ( meshes_.contains( mesh ) ) util::Fail( "Mesh {} already exists.", mesh );
  gfx::ValidateMeshGeometry( positions, indices );

  meshes_.emplace( mesh, Mesh{ .positions = { positions.begin(), positions.end() }, .indices = { indices.begin(), indices.end() } } );
}

void MockGraphicsDevice2D::DestroyMesh( gfx::MeshID mesh ) {
  if ( meshes_.erase( mesh ) == 0 ) util::Fail( "Mesh {} does not exist.", mesh );
}

void MockGraphicsDevice2D::BeginFrame() {
  if ( inFrame_ ) util::Fail( "BeginFrame() was called during a frame." );

  frames_.emplace_back();
  inFrame_ = true;
}

std::unique_ptr<gfx::RenderTarget2D> MockGraphicsDevice2D::CreateWindowTarget( WindowID window ) {
  if ( windows_ != nullptr ) windows_->CheckID( window );

  ++targetsMade_;
  return std::make_unique<MockRenderTarget2D>( *this, window );
}

void MockGraphicsDevice2D::EndFrame() {
  if ( !inFrame_ ) util::Fail( "EndFrame() was called outside a frame." );

  inFrame_ = false;
}

size_t MockGraphicsDevice2D::MeshCount() const noexcept {
  return meshes_.size();
}

bool MockGraphicsDevice2D::HasMesh( gfx::MeshID mesh ) const {
  return meshes_.contains( mesh );
}

const MockGraphicsDevice2D::Mesh & MockGraphicsDevice2D::MeshOf( gfx::MeshID mesh ) const {
  const auto found = meshes_.find( mesh );
  if ( found == meshes_.end() ) util::Fail( "Mesh {} does not exist.", mesh );

  return found->second;
}

size_t MockGraphicsDevice2D::TargetCount() const noexcept {
  return targets_.size();
}

size_t MockGraphicsDevice2D::TargetsMade() const noexcept {
  return targetsMade_;
}

const MockRenderTarget2D * MockGraphicsDevice2D::TargetFor( WindowID window ) const {
  const auto found = std::ranges::find( targets_, window, &MockRenderTarget2D::Window );
  return found == targets_.end() ? nullptr : *found;
}

bool MockGraphicsDevice2D::InFrame() const noexcept {
  return inFrame_;
}

size_t MockGraphicsDevice2D::FrameCount() const noexcept {
  return inFrame_ ? frames_.size() - 1 : frames_.size();
}

std::span<const MockGraphicsDevice2D::RenderCall> MockGraphicsDevice2D::Frame( size_t frame ) const {
  if ( frame >= FrameCount() )
    util::Fail( "Frame {} has not ended: {} frames have.", frame, FrameCount() );

  return frames_[frame];
}

std::span<const MockGraphicsDevice2D::RenderCall> MockGraphicsDevice2D::LastFrame() const {
  if ( FrameCount() == 0 ) util::Fail( "No frame has ended." );

  return frames_[FrameCount() - 1];
}

MockRenderTarget2D::MockRenderTarget2D( MockGraphicsDevice2D & device, WindowID window )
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
