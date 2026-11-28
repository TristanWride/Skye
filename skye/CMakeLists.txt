add_library(skye STATIC
  src/Component.cpp
  src/Entity.cpp
  src/Event.cpp
  src/SparseSet.cpp
  src/Util.cpp
  src/input/InputSystem.cpp
  src/window/WindowManager.cpp
)
add_library(skye::skye ALIAS skye)
target_include_directories(skye PUBLIC include)
target_compile_features(skye PUBLIC cxx_std_23)

if (SKYE_BUILD_TESTING)
  # Games link this to get Skye, Skye's test helpers (such as MockInputService), googletest and gmock.
  # Code still includes the googletest headers it uses directly.
  add_library(skye_testing STATIC
    testing/src/InputDriver.cpp
    testing/src/MockInputService.cpp
    testing/src/MockWindowManager.cpp
    testing/src/RecordingEventHandler.cpp
  )
  add_library(skye::testing ALIAS skye_testing)
  target_include_directories(skye_testing PUBLIC testing/include)
  target_link_libraries(skye_testing PUBLIC skye::skye GTest::gtest GTest::gmock)
endif ()

# SDL 3 backends for Skye's platform interfaces. The headers do not include SDL, but code that
# calls SDL itself (initialising it, creating the window) includes and links SDL directly.
add_library(skye_sdl STATIC
  sdl/src/SDLInputCodes.cpp
  sdl/src/SDLInputService.cpp
  sdl/src/SDLWindowManager.cpp
)
add_library(skye::sdl ALIAS skye_sdl)
target_include_directories(skye_sdl PUBLIC sdl/include)
target_link_libraries(skye_sdl PUBLIC skye::skye PRIVATE SDL3::SDL3)

# The program's entry point for the SDL backend: main() (and WinMain() on Windows) runs the game's skye::CreateApp()
# under SDL's main callbacks. Link it into the game's executable only, so tests and tools that link skye::sdl keep
# their own main(). The linker pulls the entry point out of this static library because the C runtime's startup code
# references main() (or WinMain() for a WIN32_EXECUTABLE), so either subsystem works.
add_library(skye_sdl_main STATIC
  sdl/src/SDLAppRunner.cpp
)
add_library(skye::sdl_main ALIAS skye_sdl_main)
target_link_libraries(skye_sdl_main PUBLIC skye::sdl PRIVATE SDL3::SDL3)
