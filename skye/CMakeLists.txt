add_library (skye STATIC
  src/App.cpp
  src/Component.cpp
  src/Config.cpp
  src/Entity.cpp
  src/Event.cpp
  src/FrameTime.cpp
  src/Ini.cpp
  src/MenuText.cpp
  src/Options.cpp
  src/OptionsConfig.cpp
  src/SparseSet.cpp
  src/Text.cpp
  src/Util.cpp
  src/gfx/RenderSystem2D.cpp
  src/gfx/RenderTarget2D.cpp
  src/input/ControlNames.cpp
  src/input/InputSystem.cpp
  src/input/SavedBindings.cpp
  src/window/WindowManager.cpp
)
add_library (skye::skye ALIAS skye)
target_include_directories (skye PUBLIC include)
target_compile_features (skye PUBLIC cxx_std_23)

if (SKYE_BUILD_TESTING)
  # Games link this to get Skye, Skye's test helpers (such as MockInputService), googletest and gmock.
  # Code still includes the googletest headers it uses directly.
  add_library (skye_testing STATIC
    testing/src/FakeOptions.cpp
    testing/src/InputDriver.cpp
    testing/src/MockClock.cpp
    testing/src/MockInputService.cpp
    testing/src/MockRenderSystem2D.cpp
    testing/src/MockStorage.cpp
    testing/src/MockWindowManager.cpp
    testing/src/RecordingEventHandler.cpp
  )
  add_library (skye::testing ALIAS skye_testing)
  target_include_directories (skye_testing PUBLIC testing/include)
  target_link_libraries (skye_testing PUBLIC skye::skye GTest::gtest GTest::gmock)
endif ()

# SDL 3 backends for Skye's platform interfaces. The headers do not include SDL, but code that
# calls SDL itself (initialising it, creating the window) includes and links SDL directly.
add_library (skye_sdl STATIC
  sdl/src/SDLClock.cpp
  sdl/src/SDLInputCodes.cpp
  sdl/src/SDLInputService.cpp
  sdl/src/SDLStorage.cpp
  sdl/src/SDLWindowManager.cpp
)
add_library (skye::sdl ALIAS skye_sdl)

# The 2D render systems the SDL backend can offer. SDL_GPU is the only one so far; others can be added here later.
if (NOT SKYE_SDL_GPU)
  message (FATAL_ERROR
    "Skye has no 2D render system to build: SKYE_SDL_GPU is OFF and it is the only one. Turn SKYE_SDL_GPU on.")
endif ()

target_include_directories (skye_sdl PUBLIC sdl/include)
target_link_libraries (skye_sdl PUBLIC skye::skye PRIVATE SDL3::SDL3)

if (SKYE_SDL_GPU)
  target_sources (skye_sdl PRIVATE sdl/src/SDLGPURenderSystem2D.cpp)

  # SDLGPURenderSystem2D's shaders, compiled from HLSL at build time with dxc and embedded in the library as a generated
  # header. dxc ships with the Vulkan SDK, whose installer may not set VULKAN_SDK for this shell, so every installed SDK
  # is searched too, newest first. It writes SPIR-V (Vulkan) and DXIL (Direct3D 12); the Vulkan SDK's dxc validates and
  # signs DXIL itself, so no separate dxil.dll is needed.
  file (GLOB SKYE_VULKAN_SDK_BIN_DIRS LIST_DIRECTORIES true "C:/VulkanSDK/*/Bin")
  list (SORT SKYE_VULKAN_SDK_BIN_DIRS COMPARE NATURAL ORDER DESCENDING)
  find_program (SKYE_DXC dxc HINTS "$ENV{VULKAN_SDK}/Bin" ${SKYE_VULKAN_SDK_BIN_DIRS} DOC "dxc, the HLSL compiler used for Skye's shaders")
  if (NOT SKYE_DXC)
    message (FATAL_ERROR
      "Skye needs dxc to compile its SDL_GPU shaders, and could not find it. Install the Vulkan SDK "
      "(https://vulkan.lunarg.com), set VULKAN_SDK to it, or set SKYE_DXC to the path of dxc.")
  endif ()

  set (SKYE_SHADER_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/sdl/shaders/Mesh2D.hlsl")
  set (SKYE_SHADER_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
  set (SKYE_SHADER_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/skye/sdl/Mesh2DShaders.hpp")
  set (SKYE_SHADER_BINARIES)
  set (SKYE_SHADER_EMBEDS)
  # Each entry: the stage (naming the embedded arrays), then dxc's target profile and entry point.
  foreach (shader IN ITEMS "VERTEX;vs_6_0;VSMain" "FRAGMENT;ps_6_0;PSMain")
    list (GET shader 0 stage)
    list (GET shader 1 profile)
    list (GET shader 2 entry)
    foreach (format IN ITEMS SPIRV DXIL)
      string (TOLOWER "${stage}.${format}" binary_name)
      set (binary "${SKYE_SHADER_BINARY_DIR}/mesh2d.${binary_name}")
      if (format STREQUAL "SPIRV")
        set (format_flags -spirv)
      else ()
        set (format_flags)
      endif ()
      add_custom_command (
        OUTPUT "${binary}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${SKYE_SHADER_BINARY_DIR}"
        COMMAND "${SKYE_DXC}" ${format_flags} -WX -T ${profile} -E ${entry} -Fo "${binary}" "${SKYE_SHADER_SOURCE}"
        DEPENDS "${SKYE_SHADER_SOURCE}"
        COMMENT "Compiling Mesh2D.hlsl ${entry} to ${format}"
        VERBATIM
      )
      list (APPEND SKYE_SHADER_BINARIES "${binary}")
      list (APPEND SKYE_SHADER_EMBEDS "MESH2D_${stage}_${format}=${binary}")
    endforeach ()
  endforeach ()

  add_custom_command (
    OUTPUT "${SKYE_SHADER_HEADER}"
    COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${SKYE_SHADER_HEADER}" -P "${CMAKE_CURRENT_SOURCE_DIR}/sdl/shaders/EmbedShaders.cmake" ${SKYE_SHADER_EMBEDS}
    DEPENDS ${SKYE_SHADER_BINARIES} "${CMAKE_CURRENT_SOURCE_DIR}/sdl/shaders/EmbedShaders.cmake"
    COMMENT "Embedding Skye's SDL_GPU shaders"
    VERBATIM
  )
  target_sources (skye_sdl PRIVATE "${SKYE_SHADER_HEADER}" "${SKYE_SHADER_SOURCE}")
  set_source_files_properties ("${SKYE_SHADER_SOURCE}" PROPERTIES HEADER_FILE_ONLY TRUE)
  target_include_directories (skye_sdl PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
endif ()

# The program's entry point for the SDL backend: main() (and WinMain() on Windows) runs the game's skye::CreateApp()
# under SDL's main callbacks. Link it into the game's executable only, so tests and tools that link skye::sdl keep
# their own main(). The linker pulls the entry point out of this static library because the C runtime's startup code
# references main() (or WinMain() for a WIN32_EXECUTABLE), so either subsystem works.
add_library (skye_sdl_main STATIC
  sdl/src/SDLAppRunner.cpp
)
add_library (skye::sdl_main ALIAS skye_sdl_main)
target_link_libraries (skye_sdl_main PUBLIC skye::sdl PRIVATE SDL3::SDL3)
# Which render systems the runner offers, to match what skye_sdl was built with.
target_compile_definitions (skye_sdl_main PRIVATE SKYE_SDL_GPU=$<BOOL:${SKYE_SDL_GPU}>)
