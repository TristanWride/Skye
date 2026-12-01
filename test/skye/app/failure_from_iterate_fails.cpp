#include "app_test.hpp"
#include "skye/App.hpp"

#include <memory>
#include <span>

/// @file
/// Iterate() returns Failure.

namespace {

/// Fails every frame.
class FailingApp final : public skye::App {
public:
  skye::AppResult Iterate( const skye::FrameTime & ) override {
    return skye::AppResult::Failure;
  }
};

}

std::unique_ptr<skye::App> skye::CreateApp( AppContext &, std::span<char * const> ) {
  if ( !app_test::UsesOffscreenDriver() ) return nullptr;
  return std::make_unique<FailingApp>();
}
