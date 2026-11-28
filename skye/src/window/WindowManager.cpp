#include "skye/window/WindowManager.hpp"

#include "skye/Util.hpp"

namespace skye::window {

void WindowManager::CheckSize( IVec2 size ) {
  if ( size.x() <= 0 || size.y() <= 0 )
    util::Fail( "Window size ( {}, {} ) must be positive.", size.x(), size.y() );
}

void WindowManager::CheckSizeLimit( IVec2 limit ) {
  if ( limit.x() < 0 || limit.y() < 0 )
    util::Fail( "Window size limit ( {}, {} ) must not be negative.", limit.x(), limit.y() );
}

void WindowManager::CheckMode( WindowMode mode ) {
  if ( mode != WindowMode::Windowed && mode != WindowMode::Fullscreen )
    util::Fail( "Window mode {} is not a valid mode.", static_cast<int>( mode ) );
}

}
