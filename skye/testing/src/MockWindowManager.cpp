#include "skye/testing/MockWindowManager.hpp"

#include "skye/Util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace skye::testing {

using window::WindowDesc;
using window::WindowMode;

void MockWindowManager::SimulateFocus( WindowID window, bool focused ) {
  MockWindow & state = Get( window );
  if ( focused )
    Focus( state );
  else
    state.focused = false;
}

void MockWindowManager::SimulateDisplayScale( WindowID window, float scale ) {
  MockWindow & state = Get( window );
  if ( !( scale > 0.0f ) )
    util::Fail( "Display scale {} must be positive.", scale );

  state.displayScale = scale;
}

WindowID MockWindowManager::OpenWindow( const WindowDesc & desc ) {
  CheckSize( desc.size );
  CheckMode( desc.mode );

  const WindowID id    = ids_.CreateID();
  const auto     index = static_cast<size_t>( ids_.IndexOf( id ) );
  if ( index >= windows_.size() )
    windows_.resize( index + 1 );

  MockWindow & state = windows_[index];
  state              = MockWindow{ .id = id, .title = desc.title, .size = desc.size, .mode = desc.mode, .resizable = desc.resizable, .hidden = desc.hidden };
  if ( !state.hidden )
    Focus( state );
  return id;
}

void MockWindowManager::AddObserver( MockWindowObserver & observer ) {
  if ( std::ranges::contains( observers_, &observer ) )
    util::Fail( "The window observer is already added." );

  observers_.push_back( &observer );
}

void MockWindowManager::RemoveObserver( MockWindowObserver & observer ) {
  const auto found = std::ranges::find( observers_, &observer );
  if ( found == observers_.end() )
    util::Fail( "The window observer was not added." );

  observers_.erase( found );
}

void MockWindowManager::CloseWindow( WindowID window ) {
  MockWindow & state = Get( window );
  CheckUnclaimed( window );
  for ( MockWindowObserver * observer : observers_ )
    observer->OnWindowClosing( window );

  ids_.DestroyID( window );
  state = MockWindow{};
}

bool MockWindowManager::IsOpen( WindowID window ) const {
  return ids_.IsAlive( window );
}

std::vector<WindowID> MockWindowManager::Windows() const {
  auto open = std::vector<WindowID>{};
  for ( const MockWindow & state : windows_ )
    if ( state.id != NO_WINDOW ) open.push_back( state.id );
  return open;
}

size_t MockWindowManager::WindowCount() const {
  auto count = size_t{ 0 };
  for ( const MockWindow & state : windows_ )
    if ( state.id != NO_WINDOW ) ++count;
  return count;
}

std::string MockWindowManager::Title( WindowID window ) const {
  return Get( window ).title;
}

std::array<int32_t, 2> MockWindowManager::Size( WindowID window ) const {
  return Get( window ).size;
}

std::array<int32_t, 2> MockWindowManager::PixelSize( WindowID window ) const {
  const MockWindow & state = Get( window );
  return std::array<int32_t, 2>{ static_cast<int32_t>( std::lround( state.size[0] * state.displayScale ) ),
                                 static_cast<int32_t>( std::lround( state.size[1] * state.displayScale ) ) };
}

float MockWindowManager::DisplayScale( WindowID window ) const {
  return Get( window ).displayScale;
}

std::array<int32_t, 2> MockWindowManager::Position( WindowID window ) const {
  return Get( window ).position;
}

std::array<int32_t, 2> MockWindowManager::MinimumSize( WindowID window ) const {
  return Get( window ).minimumSize;
}

std::array<int32_t, 2> MockWindowManager::MaximumSize( WindowID window ) const {
  return Get( window ).maximumSize;
}

WindowMode MockWindowManager::Mode( WindowID window ) const {
  return Get( window ).mode;
}

bool MockWindowManager::IsMinimised( WindowID window ) const {
  return Get( window ).minimised;
}

bool MockWindowManager::IsMaximised( WindowID window ) const {
  return Get( window ).maximised;
}

bool MockWindowManager::IsFocused( WindowID window ) const {
  return Get( window ).focused;
}

bool MockWindowManager::IsHidden( WindowID window ) const {
  return Get( window ).hidden;
}

bool MockWindowManager::IsResizable( WindowID window ) const {
  return Get( window ).resizable;
}

void MockWindowManager::SetTitle( WindowID window, std::string_view title ) {
  Get( window ).title = title;
}

void MockWindowManager::SetSize( WindowID window, std::array<int32_t, 2> size ) {
  MockWindow & state = Get( window );
  CheckSize( size );
  state.size = size;
  Clamp( state );
}

void MockWindowManager::SetPosition( WindowID window, std::array<int32_t, 2> position ) {
  Get( window ).position = position;
}

void MockWindowManager::SetMode( WindowID window, WindowMode mode ) {
  MockWindow & state = Get( window );
  CheckMode( mode );
  state.mode = mode;
}

void MockWindowManager::SetResizable( WindowID window, bool resizable ) {
  Get( window ).resizable = resizable;
}

void MockWindowManager::SetMinimumSize( WindowID window, std::array<int32_t, 2> size ) {
  MockWindow & state = Get( window );
  CheckSizeLimit( size );
  state.minimumSize = size;
  Clamp( state );
}

void MockWindowManager::SetMaximumSize( WindowID window, std::array<int32_t, 2> size ) {
  MockWindow & state = Get( window );
  CheckSizeLimit( size );
  state.maximumSize = size;
  Clamp( state );
}

void MockWindowManager::Minimise( WindowID window ) {
  MockWindow & state = Get( window );
  state.minimised    = true;
  state.focused      = false;
}

void MockWindowManager::Maximise( WindowID window ) {
  MockWindow & state = Get( window );
  if ( !state.resizable ) return;

  state.maximised = true;
  state.minimised = false;
}

void MockWindowManager::Restore( WindowID window ) {
  MockWindow & state = Get( window );
  state.minimised    = false;
  state.maximised    = false;
}

void MockWindowManager::Show( WindowID window ) {
  Get( window ).hidden = false;
}

void MockWindowManager::Hide( WindowID window ) {
  MockWindow & state = Get( window );
  state.hidden       = true;
  state.focused      = false;
}

void MockWindowManager::Raise( WindowID window ) {
  MockWindow & state = Get( window );
  if ( !state.hidden && !state.minimised )
    Focus( state );
}

void MockWindowManager::Focus( MockWindow & window ) {
  for ( MockWindow & other : windows_ )
    other.focused = false;
  window.focused = true;
}

void MockWindowManager::Clamp( MockWindow & window ) {
  // Minimum first, then maximum, as SDL applies them.
  if ( window.minimumSize[0] > 0 && window.size[0] < window.minimumSize[0] ) window.size[0] = window.minimumSize[0];
  if ( window.minimumSize[1] > 0 && window.size[1] < window.minimumSize[1] ) window.size[1] = window.minimumSize[1];
  if ( window.maximumSize[0] > 0 && window.size[0] > window.maximumSize[0] ) window.size[0] = window.maximumSize[0];
  if ( window.maximumSize[1] > 0 && window.size[1] > window.maximumSize[1] ) window.size[1] = window.maximumSize[1];
}

}
