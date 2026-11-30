#include "skye/Component.hpp"

namespace skye::detail {

ComponentTypeID NextComponentTypeID() noexcept {
  // Process-wide, shared by every registry and system. Single-threaded like the rest of the engine.
  static constinit ComponentTypeID next = 0;
  return next++;
}

}
