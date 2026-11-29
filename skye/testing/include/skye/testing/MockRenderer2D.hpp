#pragma once

#include "skye/Options.hpp"
#include "skye/WindowID.hpp"
#include "skye/gfx/MeshID.hpp"
#include "skye/gfx/Renderer2D.hpp"
#include "skye/testing/FakeOptions.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string_view>
#include <vector>

namespace skye::testing {

// Renderer2D that draws nothing and records its meshes and what it was asked to draw, frame by frame, for tests of
// code that renders (such as gfx::RenderSystem). It knows no windows, so it accepts any window ID; it still fails, as
// a real backend does, on Render() or EndFrame() outside a frame, on BeginFrame() inside one, on invalid mesh geometry
// or IDs, and on instances of meshes it does not have. Its backend ID is BACKEND_ID, and its options are whichever a
// test describes (none by default), held by a FakeOptions.
class MockRenderer2D final : public gfx::Renderer2D {
public:
  static constexpr std::string_view BACKEND_ID = "mock";

  // One Render() call.
  struct RenderCall {
    WindowID                       window = 0;
    gfx::View2D                    view;
    std::vector<gfx::MeshInstance> instances;      // A copy of the span's contents.
    const gfx::MeshInstance *      data = nullptr; // The span's data pointer, to check where the caller kept them.
  };

  // A live mesh's geometry, copied from CreateMesh().
  struct Mesh {
    std::vector<std::array<float, 2>> positions;
    std::vector<uint32_t>             indices;

    // Compares every field.
    friend bool operator==( const Mesh &, const Mesh & ) = default;
  };

private:
  std::map<gfx::MeshID, Mesh>          meshes_;
  std::vector<std::vector<RenderCall>> frames_; // Ended frames, then the current one while inFrame_.
  bool                                 inFrame_{ false };
  FakeOptions                          options_;

public:
  // Starts with no meshes and no frames recorded, and with the options described, by ID. Fails if a descriptor is
  // invalid or a key repeats.
  explicit MockRenderer2D( std::span<const OptionDescriptor> options = {} );

  MockRenderer2D( const MockRenderer2D & )             = delete;
  MockRenderer2D & operator=( const MockRenderer2D & ) = delete;

  // Returns BACKEND_ID.
  [[nodiscard]] std::string_view BackendID() const noexcept override;

  // Returns the options described at construction.
  [[nodiscard]] FakeOptions & GetOptions() override;

  // Records the mesh. Fails if the ID is 0 or in use, or the geometry is invalid.
  void CreateMesh( gfx::MeshID mesh, std::span<const std::array<float, 2>> positions, std::span<const uint32_t> indices ) override;

  // Forgets the mesh. Fails if there is no such mesh.
  void DestroyMesh( gfx::MeshID mesh ) override;

  // Starts recording a frame. Fails if a frame is already started.
  void BeginFrame() override;

  // Records the call. Fails if no frame is started or an instance's mesh does not exist.
  void Render( WindowID window, const gfx::View2D & view, std::span<const gfx::MeshInstance> instances ) override;

  // Ends the frame. Fails if no frame is started.
  void EndFrame() override;

  // Returns how many meshes are alive.
  [[nodiscard]] size_t MeshCount() const noexcept;

  // Returns whether a mesh with the ID is alive.
  [[nodiscard]] bool HasMesh( gfx::MeshID mesh ) const;

  // Returns a live mesh's geometry. Fails if there is no such mesh.
  [[nodiscard]] const Mesh & MeshOf( gfx::MeshID mesh ) const;

  // Returns whether a frame is started and not yet ended.
  [[nodiscard]] bool InFrame() const noexcept;

  // Returns how many frames have ended.
  [[nodiscard]] size_t FrameCount() const noexcept;

  // Returns the Render() calls of an ended frame, oldest frame 0. Fails if there is no such frame.
  [[nodiscard]] std::span<const RenderCall> Frame( size_t frame ) const;

  // Returns the Render() calls of the latest ended frame. Fails if no frame has ended.
  [[nodiscard]] std::span<const RenderCall> LastFrame() const;
};

}
