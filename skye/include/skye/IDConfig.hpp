#pragma once

namespace skye {

/// Whether IDs carry generations. Generations only detect stale IDs, they do not make using one correct, so they exist
/// to catch bugs in debug builds and are off (0 generation bits) when NDEBUG is defined.
#ifdef NDEBUG
inline constexpr bool ID_GENERATIONS = false;
#else
inline constexpr bool ID_GENERATIONS = true;
#endif

/// Returns debugBits when ID_GENERATIONS is on and 0 when it is off: the generation bits of an allocator.
[[nodiscard]] constexpr unsigned GenerationBitsFor( unsigned debugBits ) noexcept {
  return ID_GENERATIONS ? debugBits : 0;
}

}
