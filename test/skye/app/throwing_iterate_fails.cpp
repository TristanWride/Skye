#include "app_test.hpp"
#include "skye/App.hpp"

#include <memory>
#include <span>
#include <stdexcept>

/// @file
/// Iterate() throws.

namespace {

/// Throws from every frame.
class ThrowingApp final : public skye::App {
public:
  skye::AppResult Iterate( const skye::FrameTime & ) override {
    throw std::runtime_error{ "sdl_app_test: Iterate() threw, as the scenario asks" };
  }
};

}

std::unique_ptr<skye::App> skye::CreateApp( AppContext &, std::span<char * const> ) {
  if ( !app_test::UsesOffscreenDriver() ) return nullptr;
  return std::make_unique<ThrowingApp>();
}
