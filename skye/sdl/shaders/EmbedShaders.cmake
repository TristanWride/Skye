# Writes a C++ header embedding compiled shader bytecode, so the binary carries its shaders and nothing is loaded from
# disk at run time. Run as a script:
#
#   cmake -DOUTPUT=<header> -P EmbedShaders.cmake NAME=<file> [NAME=<file>...]
#
# Each NAME=<file> pair becomes `inline constexpr std::array<uint8_t, N> NAME` in namespace skye::gfx::shaders,
# holding the file's bytes.

if (NOT OUTPUT)
  message (FATAL_ERROR "EmbedShaders.cmake needs -DOUTPUT=<header>")
endif ()

set (content "// Generated at build time by skye/sdl/shaders/EmbedShaders.cmake. Do not edit.\n#pragma once\n\n#include <array>\n#include <cstdint>\n\nnamespace skye::gfx::shaders {\n")

# Arguments after -P <script> are the NAME=<file> pairs.
set (pairs_started FALSE)
math (EXPR last_arg "${CMAKE_ARGC} - 1")
foreach (index RANGE 1 ${last_arg})
  set (arg "${CMAKE_ARGV${index}}")
  if (NOT pairs_started)
    if (arg STREQUAL "-P")
      math (EXPR script_index "${index} + 1")
    elseif (DEFINED script_index AND index EQUAL script_index)
      set (pairs_started TRUE)
    endif ()
    continue ()
  endif ()

  if (NOT arg MATCHES "^([A-Z0-9_]+)=(.+)$")
    message (FATAL_ERROR "EmbedShaders.cmake: expected NAME=<file>, got \"${arg}\"")
  endif ()
  set (name "${CMAKE_MATCH_1}")
  set (file "${CMAKE_MATCH_2}")

  file (READ "${file}" hex HEX)
  string (LENGTH "${hex}" hex_length)
  math (EXPR size "${hex_length} / 2")
  if (size EQUAL 0)
    message (FATAL_ERROR "EmbedShaders.cmake: ${file} is empty")
  endif ()

  # 32 bytes (64 hex digits) per line.
  string (APPEND content "\ninline constexpr std::array<uint8_t, ${size}> ${name}{\n")
  foreach (offset RANGE 0 ${hex_length} 64)
    if (offset LESS hex_length)
      string (SUBSTRING "${hex}" ${offset} 64 line)
      string (REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," line "${line}")
      string (APPEND content "  ${line}\n")
    endif ()
  endforeach ()
  string (APPEND content "};\n")
endforeach ()

string (APPEND content "\n}\n")

# Rewritten only when the bytes change, so code including the header is not rebuilt needlessly.
file (CONFIGURE OUTPUT "${OUTPUT}" CONTENT "${content}" @ONLY)
