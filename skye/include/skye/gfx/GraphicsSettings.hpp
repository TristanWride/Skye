#pragma once

#include "skye/OptionsStore.hpp"
#include "skye/Storage.hpp"
#include "skye/gfx/Renderer2D.hpp"

#include <string>
#include <string_view>

namespace skye::gfx {

// The file in the user's storage that graphics options are saved in, one section per backend.
constexpr std::string_view GRAPHICS_SETTINGS_PATH = "graphics.ini";

// Returns the section a backend's graphics options are saved in: "graphics." and its ID, such as "graphics.sdl_gpu".
[[nodiscard]] std::string GraphicsSettingsSection( std::string_view backendID );

// Returns a store binding the renderer's options to its backend's section of GRAPHICS_SETTINGS_PATH in the storage.
// Reads nothing yet. The storage and renderer must outlive the store.
[[nodiscard]] OptionsStore MakeGraphicsSettings( Storage & storage, Renderer2D & renderer );

}
