#include "app_test.hpp"
#include "skye/App.hpp"

#include <memory>
#include <span>

/// @file
/// CreateApp() returns null: initialisation fails.

std::unique_ptr<skye::App> skye::CreateApp( AppContext &, std::span<char * const> ) {
  if ( !app_test::UsesOffscreenDriver() ) return nullptr;

  // Initialisation fails here, not because the driver check did.
  return nullptr;
}
