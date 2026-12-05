cmake_minimum_required (VERSION 4.4)

project (Skye)
enable_language (CXX)

option (SKYE_BUILD_TESTS "Build the Skye unit tests" ${PROJECT_IS_TOP_LEVEL})
option (SKYE_BUILD_EXAMPLES "Build the Skye examples" ${PROJECT_IS_TOP_LEVEL})
option (SKYE_BUILD_TESTING "Build skye::testing, Skye's googletest-based test helpers for games" ON)
option (SKYE_BUILD_DOCS "Build the Skye API documentation, which needs Doxygen (target skye_docs)" OFF)
option (SKYE_SDL_GPU "Build the SDL_GPU 2D render system, which needs dxc to compile its shaders" ON)

if (SKYE_BUILD_TESTS AND NOT SKYE_BUILD_TESTING)
  message (FATAL_ERROR
    "SKYE_BUILD_TESTS=ON requires SKYE_BUILD_TESTING=ON: Skye's tests are built on skye::testing. "
    "Turn SKYE_BUILD_TESTING on, or turn SKYE_BUILD_TESTS off.")
endif ()

# Skye needs C++ exceptions: util::Fail throws util::Failure, and the tests check failures by catching it.
include (CheckCXXSourceCompiles)
check_cxx_source_compiles ("
  #if !__cpp_exceptions
  #error Exceptions are disabled
  #endif
  int main() { return 0; }"
  SKYE_COMPILER_HAS_EXCEPTIONS)
if (NOT SKYE_COMPILER_HAS_EXCEPTIONS)
  message (FATAL_ERROR
    "Skye needs C++ exceptions, which the compiler flags disable. Enable exceptions "
    "(remove /EHs-c-, -fno-exceptions or similar; Emscripten needs -fwasm-exceptions).")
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

# Optional API documentation: configure with -DSKYE_BUILD_DOCS=ON, then build the skye_docs target. Needs Doxygen.
if (SKYE_BUILD_DOCS)
  find_package (Doxygen REQUIRED)

  set (DOXYGEN_PROJECT_NAME "Skye")
  set (DOXYGEN_PROJECT_BRIEF "A C++23 game engine")
  set (DOXYGEN_PROJECT_LOGO "${CMAKE_CURRENT_SOURCE_DIR}/assets/logo.png") # Shown instead of the name (melange.css).
  set (DOXYGEN_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/docs")

  # The first sentence of a comment is its brief description.
  set (DOXYGEN_JAVADOC_AUTOBRIEF YES)
  set (DOXYGEN_QT_AUTOBRIEF YES)
  set (DOXYGEN_MARKDOWN_SUPPORT YES)
  set (DOXYGEN_USE_MDFILE_AS_MAINPAGE "${CMAKE_CURRENT_SOURCE_DIR}/docs/index.md")
  # Name heading anchors as GitHub does, so the guides' links (#11-performance-notes) work in both. Needs Doxygen 1.9.8.
  set (DOXYGEN_MARKDOWN_ID_STYLE GITHUB)
  set (DOXYGEN_TOC_INCLUDE_HEADINGS 6)

  set (DOXYGEN_RECURSIVE YES)
  set (DOXYGEN_EXTRACT_ALL YES)
  set (DOXYGEN_EXTRACT_PRIVATE NO)
  set (DOXYGEN_EXCLUDE_SYMBOLS "detail" "*::detail" "*::detail::*")

  set (DOXYGEN_QUIET YES)
  set (DOXYGEN_WARNINGS YES)
  set (DOXYGEN_WARN_IF_UNDOCUMENTED YES)
  set (DOXYGEN_WARN_IF_DOC_ERROR YES)

  set (DOXYGEN_GENERATE_HTML YES)
  set (DOXYGEN_GENERATE_LATEX NO)

  # Follow the system light or dark preference, with a toggle button. docs/theme/melange.css overrides the colours.
  set (DOXYGEN_HTML_COLORSTYLE TOGGLE)
  set (DOXYGEN_HTML_EXTRA_STYLESHEET "${CMAKE_CURRENT_SOURCE_DIR}/docs/theme/melange.css")

  doxygen_add_docs (skye_docs
    "${CMAKE_CURRENT_SOURCE_DIR}/skye/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/skye/sdl/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/skye/testing/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/docs"
    COMMENT "Generating Skye's API documentation")
endif ()
