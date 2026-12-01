#include "skye/sdl/SDLWindowManager.hpp"

#include "skye/Util.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <type_traits>
#include <utility>

namespace skye::sdl {

// The header names SDL_WindowID as uint32_t to avoid including SDL.
static_assert( std::is_same_v<SDL_WindowID, uint32_t> );

SDLWindowManager::VideoSubsystem::VideoSubsystem() {
  if ( !SDL_InitSubSystem( SDL_INIT_VIDEO ) )
    util::Fail( "Could not initialise SDL video: {}", SDL_GetError() );
}

SDLWindowManager::VideoSubsystem::~VideoSubsystem() {
  SDL_QuitSubSystem( SDL_INIT_VIDEO );
}

void SDLWindowManager::WindowDeleter::operator()( SDL_Window * window ) const noexcept {
  SDL_DestroyWindow( window );
}

SDLWindowManager::SDLWindowManager() = default;

/// After the observers have heard, members do the work: slots_ destroys every window, then video_ quits the subsystem.
SDLWindowManager::~SDLWindowManager() {
  for ( const Slot & slot : slots_ )
    if ( slot.window != nullptr ) NotifyClosing( slot );
}

void SDLWindowManager::AddObserver( SDLWindowObserver & observer ) {
  if ( std::ranges::contains( observers_, &observer ) )
    util::Fail( "The window observer is already added." );

  observers_.push_back( &observer );
}

void SDLWindowManager::RemoveObserver( SDLWindowObserver & observer ) {
  const auto found = std::ranges::find( observers_, &observer );
  if ( found == observers_.end() )
    util::Fail( "The window observer was not added." );

  observers_.erase( found );
}

SDL_Window * SDLWindowManager::NativeWindow( WindowID window ) const {
  return Get( window );
}

std::optional<WindowID> SDLWindowManager::FromSDLWindowID( uint32_t sdlWindowID ) const {
  // SDL never hands out 0, which marks free slots.
  if ( sdlWindowID == 0 ) return std::nullopt;

  for ( const Slot & slot : slots_ )
    if ( slot.sdlID == sdlWindowID ) return slot.id;
  return std::nullopt;
}

WindowID SDLWindowManager::OpenWindow( const window::WindowDesc & desc ) {
  CheckSize( desc.size );
  CheckMode( desc.mode );

  auto flags = SDL_WindowFlags{ SDL_WINDOW_HIGH_PIXEL_DENSITY };
  if ( desc.resizable ) flags |= SDL_WINDOW_RESIZABLE;
  if ( desc.hidden ) flags |= SDL_WINDOW_HIDDEN;
  if ( desc.mode == window::WindowMode::Fullscreen ) flags |= SDL_WINDOW_FULLSCREEN;

  auto window = std::unique_ptr<SDL_Window, WindowDeleter>{ SDL_CreateWindow( desc.title.c_str(), desc.size[0], desc.size[1], flags ) };
  if ( window == nullptr )
    util::Fail( "Could not open window \"{}\": {}", desc.title, SDL_GetError() );

  const SDL_WindowID sdlID = SDL_GetWindowID( window.get() );
  const WindowID     id    = ids_.CreateID();
  const auto         index = static_cast<size_t>( ids_.IndexOf( id ) );
  if ( index >= slots_.size() )
    slots_.resize( index + 1 );

  slots_[index] = Slot{ .window = std::move( window ), .id = id, .sdlID = sdlID };
  return id;
}

void SDLWindowManager::CloseWindow( WindowID window ) {
  CheckOpen( window ); // Fails for an unknown or closed window before anything is notified.
  CheckUnclaimed( window );
  Slot & slot = slots_[ids_.IndexOf( window )];
  NotifyClosing( slot );
  ids_.DestroyID( window );
  slot = Slot{};
}

bool SDLWindowManager::IsOpen( WindowID window ) const {
  return ids_.IsAlive( window );
}

std::vector<WindowID> SDLWindowManager::Windows() const {
  auto open = std::vector<WindowID>{};
  for ( const Slot & slot : slots_ )
    if ( slot.window != nullptr ) open.push_back( slot.id );
  return open;
}

size_t SDLWindowManager::WindowCount() const {
  auto count = size_t{ 0 };
  for ( const Slot & slot : slots_ )
    if ( slot.window != nullptr ) ++count;
  return count;
}

std::string SDLWindowManager::Title( WindowID window ) const {
  const char * title = SDL_GetWindowTitle( Get( window ) );
  return title != nullptr ? std::string{ title } : std::string{};
}

std::array<int32_t, 2> SDLWindowManager::Size( WindowID window ) const {
  auto size = std::array<int32_t, 2>{};
  SDL_GetWindowSize( Get( window ), &size[0], &size[1] );
  return size;
}

std::array<int32_t, 2> SDLWindowManager::PixelSize( WindowID window ) const {
  auto size = std::array<int32_t, 2>{};
  SDL_GetWindowSizeInPixels( Get( window ), &size[0], &size[1] );
  return size;
}

float SDLWindowManager::DisplayScale( WindowID window ) const {
  return SDL_GetWindowDisplayScale( Get( window ) );
}

std::array<int32_t, 2> SDLWindowManager::Position( WindowID window ) const {
  auto position = std::array<int32_t, 2>{};
  SDL_GetWindowPosition( Get( window ), &position[0], &position[1] );
  return position;
}

std::array<int32_t, 2> SDLWindowManager::MinimumSize( WindowID window ) const {
  auto size = std::array<int32_t, 2>{};
  SDL_GetWindowMinimumSize( Get( window ), &size[0], &size[1] );
  return size;
}

std::array<int32_t, 2> SDLWindowManager::MaximumSize( WindowID window ) const {
  auto size = std::array<int32_t, 2>{};
  SDL_GetWindowMaximumSize( Get( window ), &size[0], &size[1] );
  return size;
}

window::WindowMode SDLWindowManager::Mode( WindowID window ) const {
  return HasFlags( window, SDL_WINDOW_FULLSCREEN ) ? window::WindowMode::Fullscreen : window::WindowMode::Windowed;
}

bool SDLWindowManager::IsMinimised( WindowID window ) const {
  return HasFlags( window, SDL_WINDOW_MINIMIZED );
}

bool SDLWindowManager::IsMaximised( WindowID window ) const {
  return HasFlags( window, SDL_WINDOW_MAXIMIZED );
}

bool SDLWindowManager::IsFocused( WindowID window ) const {
  return HasFlags( window, SDL_WINDOW_INPUT_FOCUS );
}

bool SDLWindowManager::IsHidden( WindowID window ) const {
  return HasFlags( window, SDL_WINDOW_HIDDEN );
}

bool SDLWindowManager::IsResizable( WindowID window ) const {
  return HasFlags( window, SDL_WINDOW_RESIZABLE );
}

// SDL's results are ignored from here on: see the class comment.

void SDLWindowManager::SetTitle( WindowID window, std::string_view title ) {
  // SDL needs a terminated string.
  SDL_SetWindowTitle( Get( window ), std::string{ title }.c_str() );
}

void SDLWindowManager::SetSize( WindowID window, std::array<int32_t, 2> size ) {
  SDL_Window * native = Get( window );
  CheckSize( size );
  SDL_SetWindowSize( native, size[0], size[1] );
}

void SDLWindowManager::SetPosition( WindowID window, std::array<int32_t, 2> position ) {
  SDL_SetWindowPosition( Get( window ), position[0], position[1] );
}

void SDLWindowManager::SetMode( WindowID window, window::WindowMode mode ) {
  SDL_Window * native = Get( window );
  CheckMode( mode );
  if ( mode == window::WindowMode::Fullscreen )
    SDL_SetWindowFullscreenMode( native, nullptr );
  SDL_SetWindowFullscreen( native, mode == window::WindowMode::Fullscreen );
}

void SDLWindowManager::SetResizable( WindowID window, bool resizable ) {
  SDL_SetWindowResizable( Get( window ), resizable );
}

void SDLWindowManager::SetMinimumSize( WindowID window, std::array<int32_t, 2> size ) {
  SDL_Window * native = Get( window );
  CheckSizeLimit( size );
  SDL_SetWindowMinimumSize( native, size[0], size[1] );
}

void SDLWindowManager::SetMaximumSize( WindowID window, std::array<int32_t, 2> size ) {
  SDL_Window * native = Get( window );
  CheckSizeLimit( size );
  SDL_SetWindowMaximumSize( native, size[0], size[1] );
}

void SDLWindowManager::Minimise( WindowID window ) {
  SDL_MinimizeWindow( Get( window ) );
}

void SDLWindowManager::Maximise( WindowID window ) {
  SDL_MaximizeWindow( Get( window ) );
}

void SDLWindowManager::Restore( WindowID window ) {
  SDL_RestoreWindow( Get( window ) );
}

void SDLWindowManager::Show( WindowID window ) {
  SDL_ShowWindow( Get( window ) );
}

void SDLWindowManager::Hide( WindowID window ) {
  SDL_HideWindow( Get( window ) );
}

void SDLWindowManager::Raise( WindowID window ) {
  SDL_RaiseWindow( Get( window ) );
}

SDL_Window * SDLWindowManager::Get( WindowID window ) const {
  return OpenSlot( window ).window.get();
}

void SDLWindowManager::CheckOpen( WindowID window ) const {
  // The generation check only exists in debug builds; this one holds in every build.
  CheckID( window );
  const auto index = static_cast<size_t>( ids_.IndexOf( window ) );
  if ( index >= slots_.size() || slots_[index].window == nullptr )
    util::Fail( "Window {} is not open.", window );
}

const SDLWindowManager::Slot & SDLWindowManager::OpenSlot( WindowID window ) const {
  CheckOpen( window );
  return slots_[ids_.IndexOf( window )];
}

void SDLWindowManager::NotifyClosing( const Slot & slot ) const {
  for ( SDLWindowObserver * observer : observers_ )
    observer->OnWindowClosing( slot.id, slot.window.get() );
}

bool SDLWindowManager::HasFlags( WindowID window, uint64_t flags ) const {
  return ( SDL_GetWindowFlags( Get( window ) ) & flags ) == flags;
}

}
