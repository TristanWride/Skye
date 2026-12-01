#include "app_test.hpp"
#include "skye/App.hpp"

#include <memory>
#include <span>
#include <stdexcept>

/// @file
/// CreateApp() throws: initialisation fails.

std::unique_ptr<skye::App> skye::CreateApp( AppContext &, std::span<char * const> ) {
  if ( !app_test::UsesOffscreenDriver() ) return nullptr;
  throw std::runtime_error{ "sdl_app_test: CreateApp() threw, as the scenario asks" };
}
