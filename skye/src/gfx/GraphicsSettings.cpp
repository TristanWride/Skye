#include "skye/gfx/GraphicsSettings.hpp"

namespace skye::gfx {

std::string GraphicsSettingsSection( std::string_view backendID ) {
  return "graphics." + std::string{ backendID };
}

OptionsStore MakeGraphicsSettings( Storage & storage, Renderer2D & renderer ) {
  return OptionsStore{ storage, std::string{ GRAPHICS_SETTINGS_PATH }, GraphicsSettingsSection( renderer.BackendID() ), renderer.GetOptions() };
}

}
