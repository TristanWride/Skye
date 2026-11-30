#include "skye/window/WindowManager.hpp"

#include "skye/Util.hpp"

#include <algorithm>

namespace skye::window {

void WindowManager::ClaimWindow( WindowID window, const void * owner ) {
  if ( !IsOpen( window ) ) util::Fail( "Window {} is not open, so it cannot be claimed.", window );
  if ( IsClaimed( window ) ) util::Fail( "Window {} is already claimed: a window can be drawn by only one render system.", window );

  claims_.emplace_back( window, owner );
}

void WindowManager::ReleaseWindow( WindowID window, const void * owner ) {
  const auto found = std::ranges::find( claims_, std::pair{ window, owner } );
  if ( found == claims_.end() ) util::Fail( "Window {} is not claimed by this owner.", window );

  claims_.erase( found );
}

bool WindowManager::IsClaimed( WindowID window ) const noexcept {
  return std::ranges::any_of( claims_, [window]( const auto & claim ) { return claim.first == window; } );
}

void WindowManager::CheckUnclaimed( WindowID window ) const {
  if ( IsClaimed( window ) ) util::Fail( "Window {} was closed while it is still drawn: its render target must go first.", window );
}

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
