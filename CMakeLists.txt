cmake_minimum_required (VERSION 4.4)

project (Skye)
enable_language (CXX)

option (SKYE_BUILD_TESTS "Build the Skye unit tests" ${PROJECT_IS_TOP_LEVEL})
option (SKYE_BUILD_EXAMPLES "Build the Skye examples" ${PROJECT_IS_TOP_LEVEL})
option (SKYE_BUILD_TESTING "Build skye::testing, Skye's googletest-based test helpers for games" ON)
option (SKYE_SDL_GPU "Build the SDL_GPU 2D render system, which needs dxc to compile its shaders" ON)

if (SKYE_BUILD_TESTS AND NOT SKYE_BUILD_TESTING)
  message (FATAL_ERROR
    "SKYE_BUILD_TESTS=ON requires SKYE_BUILD_TESTING=ON: Skye's tests are built on skye::testing. "
    "Turn SKYE_BUILD_TESTING on, or turn SKYE_BUILD_TESTS off.")
endif ()

# The engine builds with exceptions disabled (util::Fail then aborts), but googletest and Skye's tests need them: they
# check failures by catching util::Failure.
if (SKYE_BUILD_TESTS OR SKYE_BUILD_TESTING)
  include (CheckCXXSourceCompiles)
  check_cxx_source_compiles ("
    #if !__cpp_exceptions
    #error Exceptions are disabled
    #endif
    int main() { return 0; }"
    SKYE_COMPILER_HAS_EXCEPTIONS)
  if (NOT SKYE_COMPILER_HAS_EXCEPTIONS)
    message (FATAL_ERROR
      "SKYE_BUILD_TESTS and SKYE_BUILD_TESTING need C++ exceptions, which the compiler flags disable. "
      "Enable exceptions, or turn off SKYE_BUILD_TESTS and SKYE_BUILD_TESTING (and BUILD_TESTING).")
  endif ()
endif ()

if (PROJECT_IS_TOP_LEVEL)
  include (CTest)
elseif (SKYE_BUILD_TESTS)
  # Registers Skye's tests. The consuming project must also call enable_testing() or
  # include(CTest) in its own root for ctest to find them.
  enable_testing ()
endif ()

if (SKYE_BUILD_TESTS)
  include (GoogleTest)
endif ()

# MSVC links ASan builds against clang_rt.asan_dynamic-x86_64.dll, which lives next to cl.exe
# and is not on PATH. Copy it beside the executable in the Asan configuration so the program
# (and gtest's post-build test discovery) can start. Call this before gtest_discover_tests().
function (skye_copy_asan_runtime target)
  if (NOT MSVC)
    return ()
  endif ()
  get_filename_component (MSVC_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
  set (ASAN_RUNTIME "${MSVC_BIN_DIR}/clang_rt.asan_dynamic-x86_64.dll")
  add_custom_command (TARGET ${target} POST_BUILD
    COMMAND "$<$<CONFIG:Asan>:${CMAKE_COMMAND};-E;copy_if_different;${ASAN_RUNTIME};$<TARGET_FILE_DIR:${target}>>"
    COMMAND_EXPAND_LISTS
  )
endfunction ()

add_subdirectory (external)

if (SKYE_BUILD_EXAMPLES)
  add_subdirectory (examples)
endif ()
add_subdirectory (skye)
if (SKYE_BUILD_TESTS)
  add_subdirectory (test)
endif ()