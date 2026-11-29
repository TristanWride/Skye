#include "skye/window/WindowManager.hpp"

#include "skye/Util.hpp"

namespace skye::window {

void WindowManager::CheckSize( std::array<int32_t, 2> size ) {
  if ( size[0] <= 0 || size[1] <= 0 )
    util::Fail( "Window size ( {}, {} ) must be positive.", size[0], size[1] );
}

void WindowManager::CheckSizeLimit( std::array<int32_t, 2> limit ) {
  if ( limit[0] < 0 || limit[1] < 0 )
    util::Fail( "Window size limit ( {}, {} ) must not be negative.", limit[0], limit[1] );
}

void WindowManager::CheckMode( WindowMode mode ) {
  if ( mode != WindowMode::Windowed && mode != WindowMode::Fullscreen )
    util::Fail( "Window mode {} is not a valid mode.", static_cast<int>( mode ) );
}

}
