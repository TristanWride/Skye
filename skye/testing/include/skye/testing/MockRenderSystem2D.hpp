#pragma once

#include "skye/Config.hpp"
#include "skye/Entity.hpp"
#include "skye/Options.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/RenderSystem2D.hpp"
#include "skye/gfx/RenderTarget2D.hpp"
#include "skye/testing/FakeOptions.hpp"
#include "skye/testing/MockWindowManager.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skye::testing {

class MockRenderSystem2D;

/// One Render() call.
struct MockRenderCall {
  WindowID                       window{ NO_WINDOW };
  gfx::View2D                    view;
  std::vector<gfx::MeshInstance> instances;       ///< A copy of the span's contents.
  const gfx::MeshInstance *      data{ nullptr }; ///< The span's data pointer, to check where the caller kept them.
};

/// RenderTarget2D that draws nothing and records its Render() calls. Made by MockRenderSystem2D::CreateWindowTarget(),
/// and fails like a real target on Render() outside a frame and on instances of meshes the render system does not have.
class MockRenderTarget2D final : public gfx::RenderTarget2D {
private:
  MockRenderSystem2D &        system_;
  WindowID                    window_{ NO_WINDOW };
  std::vector<MockRenderCall> calls_;

public:
  /// Registers with the render system.
  explicit MockRenderTarget2D( MockRenderSystem2D & system, WindowID window );

  MockRenderTarget2D( const MockRenderTarget2D & )             = delete;
  MockRenderTarget2D & operator=( const MockRenderTarget2D & ) = delete;

  /// Unregisters from the render system.
  ~MockRenderTarget2D() override;

  /// Records the call, here and in the render system's frame. Fails if no frame is started or an instance's mesh does not
  /// exist.
  void Render( const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) override;

  /// Returns the window the target was made for.
  [[nodiscard]] WindowID Window() const noexcept;

  /// Returns every Render() call the target has had, oldest first.
  [[nodiscard]] std::span<const MockRenderCall> Calls() const noexcept;
};

/// RenderSystem2D that draws nothing and records its meshes and what its targets were asked to draw, frame by frame,
/// for tests of code that renders. As with every render system, a window it makes a target for is claimed with the
/// MockWindowManager, so it fails for a window that is not open or is drawn by another render system, and closing the
/// window while it has a target fails. It also fails, as a real backend does, on EndFrame() outside a frame, on
/// BeginFrame() inside one, on invalid mesh geometry or IDs, and on instances of meshes it does not have. Like the SDL
/// one, its hooks (UploadMesh(), DiscardMesh(), BeginFrame(), EndFrame() and CreateWindowTarget()) are protected, and
/// the class is not final so that tests can derive from it and expose them to drive it directly. Its backend ID is
/// BACKEND_ID, and its options are whichever a test describes (none by default), held by a FakeOptions. Given a config
/// manager, it keeps its options in its own config file (named by GraphicsConfigName()) as real backends do: loaded at
/// construction, saved by SaveConfig() and removed by RestoreDefaults(). Without one it has no file: SaveConfig()
/// writes nothing and RestoreDefaults() only resets the options.
class MockRenderSystem2D : public gfx::RenderSystem2D {
public:
  static constexpr std::string_view BACKEND_ID = "mock";

  using RenderCall = MockRenderCall;

  /// What was still alive in a render system once its destructor had released everything: all zero if it did.
  struct Leftovers {
    size_t meshes{ 0 };
    size_t targets{ 0 };
  };

  /// A live mesh's geometry, copied from UploadMesh().
  struct Mesh {
    std::vector<std::array<float, 2>> positions;
    std::vector<uint32_t>             indices;

    /// Compares every field.
    friend bool operator==( const Mesh &, const Mesh & ) = default;
  };

private:
  friend class MockRenderTarget2D;

private:
  std::map<gfx::MeshID, Mesh>          meshes_;
  std::vector<std::vector<RenderCall>> frames_; ///< Ended frames, then the current one while inFrame_.
  bool                                 inFrame_{ false };
  FakeOptions                          options_;
  std::optional<ConfigHandler>         config_; ///< None without a config manager.
  std::vector<std::string>             configMessages_;
  std::vector<MockRenderTarget2D *>    targets_; ///< The live targets, not owned.
  size_t                               targetsMade_{ 0 };
  MockWindowManager &                  windows_;
  Leftovers *                          leftovers_{ nullptr };

public:
  /// Starts with no meshes and no frames recorded, and with the options described, by ID, and no config file. Registers
  /// the components with the registry. Fails if a descriptor is invalid or a key repeats. The registry and window
  /// manager must outlive it.
  explicit MockRenderSystem2D( EntityRegistry & registry, MockWindowManager & windows, std::span<const OptionDescriptor> options = {} );

  /// Starts as the other constructor does, then registers its config file with the config manager and loads the options
  /// from it. Fails as the other does, or if another mock render system uses the config manager, which must outlive it.
  explicit MockRenderSystem2D( EntityRegistry & registry, MockWindowManager & windows, ConfigManager & config, std::span<const OptionDescriptor> options = {} );

  MockRenderSystem2D( const MockRenderSystem2D & )             = delete;
  MockRenderSystem2D & operator=( const MockRenderSystem2D & ) = delete;

  /// Destroys the targets and meshes (see RenderSystem2D::ReleaseResources()), then reports what is left, if asked to.
  ~MockRenderSystem2D() override;

  /// Makes the destructor store in the leftovers how many meshes and targets were still alive after it released
  /// everything, so a test can check that it did. The leftovers must outlive this system.
  void ReportLeftoversTo( Leftovers & leftovers ) noexcept;

  /// Returns BACKEND_ID.
  [[nodiscard]] std::string_view BackendID() const noexcept override;

  /// Returns the options described at construction.
  [[nodiscard]] FakeOptions & GetOptions() override;

  /// Writes the options that differ from their defaults to the config file, if it has one. Returns why if the storage
  /// could not write.
  [[nodiscard]] std::expected<void, std::string> SaveConfig() override;

  /// Resets every option to its default and removes the config file, if it has one. Returns why if the storage could
  /// not remove it; the options are reset regardless.
  [[nodiscard]] std::expected<void, std::string> RestoreDefaults() override;

  /// Returns how many meshes are alive.
  [[nodiscard]] size_t MeshCount() const noexcept;

  /// Returns whether a mesh with the ID is alive.
  [[nodiscard]] bool HasMesh( gfx::MeshID mesh ) const;

  /// Returns a live mesh's geometry. Fails if there is no such mesh.
  [[nodiscard]] const Mesh & MeshOf( gfx::MeshID mesh ) const;

  /// Returns how many targets are alive.
  [[nodiscard]] size_t TargetCount() const noexcept;

  /// Returns how many targets CreateWindowTarget() has made in all, alive or not.
  [[nodiscard]] size_t TargetsMade() const noexcept;

  /// Returns the live target made for the window, or null if there is none.
  [[nodiscard]] const MockRenderTarget2D * TargetFor( WindowID window ) const;

  /// Returns whether a frame is started and not yet ended.
  [[nodiscard]] bool InFrame() const noexcept;

  /// Returns how many frames have ended.
  [[nodiscard]] size_t FrameCount() const noexcept;

  /// Returns the Render() calls of an ended frame, oldest frame 0, in the order they were made across all targets.
  /// Fails if there is no such frame.
  [[nodiscard]] std::span<const RenderCall> Frame( size_t frame ) const;

  /// Returns the Render() calls of the latest ended frame. Fails if no frame has ended.
  [[nodiscard]] std::span<const RenderCall> LastFrame() const;

protected:
  /// Returns the messages about what loading the saved options skipped since the last call, and forgets them.
  [[nodiscard]] std::vector<std::string> TakeBackendConfigMessages() override;

  /// Records the mesh. Fails if the ID is 0 or in use, or the geometry is invalid.
  void UploadMesh( gfx::MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) override;

  /// Forgets the mesh. Fails if there is no such mesh.
  void DiscardMesh( gfx::MeshID mesh ) override;

  /// Starts recording a frame. Fails if a frame is already started.
  void BeginFrame() override;

  /// Ends the frame. Fails if no frame is started.
  void EndFrame() override;

  /// Makes a MockRenderTarget2D for the window. Fails if the window is not open (in debug builds).
  [[nodiscard]] std::unique_ptr<gfx::RenderTarget2D> CreateWindowTarget( WindowID window ) override;
};

}
