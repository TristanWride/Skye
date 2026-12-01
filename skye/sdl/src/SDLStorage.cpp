#include "skye/sdl/SDLStorage.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <format>
#include <memory>
#include <utility>
#include <vector>

namespace skye::sdl {

namespace {

/// Closes a storage container whose closing result nobody needs.
struct StorageCloser {
  void operator()( SDL_Storage * storage ) const noexcept {
    SDL_CloseStorage( storage );
  }
};

using StorageHandle = std::unique_ptr<SDL_Storage, StorageCloser>;

/// SDL's properties argument for "no properties": SDL_OpenUserStorage() takes none of ours.
constexpr SDL_PropertiesID NO_PROPERTIES = 0;

/// How long to sleep between checks that a storage has become ready, in milliseconds.
constexpr uint32_t READY_POLL_INTERVAL_MS = 1;

/// Opens the user storage and waits for it to be ready, or returns why it could not.
[[nodiscard]] std::expected<StorageHandle, std::string> Open( const std::string & organisation, const std::string & application ) {
  auto storage = StorageHandle{ SDL_OpenUserStorage( organisation.c_str(), application.c_str(), NO_PROPERTIES ) };
  if ( storage == nullptr ) return std::unexpected{ std::format( "Could not open user storage for {}/{}: {}", organisation, application, SDL_GetError() ) };

  // SDL advises against spinning on readiness, since some backends need the main loop to run; desktops are ready at
  // once, so this only ever waits on platforms that open storage asynchronously.
  const uint64_t deadline = SDL_GetTicks() + static_cast<uint64_t>( SDLStorage::READY_TIMEOUT.count() );
  while ( !SDL_StorageReady( storage.get() ) ) {
    if ( SDL_GetTicks() >= deadline ) return std::unexpected{ std::format( "User storage for {}/{} did not become ready.", organisation, application ) };
    SDL_Delay( READY_POLL_INTERVAL_MS );
  }
  return storage;
}

/// Adds every file under the directory, at any depth, to files.
void CollectFiles( SDL_Storage * storage, const std::string & directory, std::vector<std::string> & files ) {
  auto       names   = std::vector<std::string>{};
  const auto collect = []( void * userdata, const char *, const char * name ) {
    static_cast<std::vector<std::string> *>( userdata )->emplace_back( name );
    return SDL_ENUM_CONTINUE;
  };
  if ( !SDL_EnumerateStorageDirectory( storage, directory.c_str(), collect, &names ) ) return;

  for ( const std::string & name : names ) {
    const std::string path = directory + STORAGE_PATH_SEPARATOR + name;
    auto              info = SDL_PathInfo{};
    if ( !SDL_GetStoragePathInfo( storage, path.c_str(), &info ) ) continue;

    if ( info.type == SDL_PATHTYPE_FILE )
      files.push_back( path );
    else if ( info.type == SDL_PATHTYPE_DIRECTORY )
      CollectFiles( storage, path, files );
  }
}

}

SDLStorage::SDLStorage( std::string organisation, std::string application )
  : organisation_{ std::move( organisation ) }
  , application_{ std::move( application ) } {}

std::optional<std::string> SDLStorage::ReadFile( std::string_view path ) {
  const auto storage = Open( organisation_, application_ );
  if ( !storage ) return std::nullopt;

  const auto pathString = std::string{ path };
  auto       length     = uint64_t{ 0 };
  if ( !SDL_GetStorageFileSize( storage->get(), pathString.c_str(), &length ) ) return std::nullopt;

  auto contents = std::string( static_cast<size_t>( length ), '\0' );
  if ( length > 0 && !SDL_ReadStorageFile( storage->get(), pathString.c_str(), contents.data(), length ) ) return std::nullopt;

  return contents;
}

std::expected<void, std::string> SDLStorage::WriteFile( std::string_view path, std::string_view contents ) {
  auto storage = Open( organisation_, application_ );
  if ( !storage ) return std::unexpected{ std::move( storage.error() ) };

  const auto pathString = std::string{ path };
  if ( !SDL_WriteStorageFile( storage->get(), pathString.c_str(), contents.data(), contents.size() ) )
    return std::unexpected{ std::format( "Could not write {}: {}", path, SDL_GetError() ) };

  // Closing is when some platforms commit the write, so its result is the write's.
  if ( !SDL_CloseStorage( storage->release() ) )
    return std::unexpected{ std::format( "Could not commit {}: {}", path, SDL_GetError() ) };
  return {};
}

std::expected<void, std::string> SDLStorage::RemoveFile( std::string_view path ) {
  auto storage = Open( organisation_, application_ );
  if ( !storage ) return std::unexpected{ std::move( storage.error() ) };

  // SDL fails to remove a missing path, which is no error here.
  const auto pathString = std::string{ path };
  auto       info       = SDL_PathInfo{};
  if ( !SDL_GetStoragePathInfo( storage->get(), pathString.c_str(), &info ) || info.type == SDL_PATHTYPE_NONE ) return {};

  if ( !SDL_RemoveStoragePath( storage->get(), pathString.c_str() ) )
    return std::unexpected{ std::format( "Could not remove {}: {}", path, SDL_GetError() ) };

  if ( !SDL_CloseStorage( storage->release() ) )
    return std::unexpected{ std::format( "Could not commit removing {}: {}", path, SDL_GetError() ) };
  return {};
}

std::expected<void, std::string> SDLStorage::MakeDirectory( std::string_view path ) {
  auto storage = Open( organisation_, application_ );
  if ( !storage ) return std::unexpected{ std::move( storage.error() ) };

  // An existing directory is success; SDL's own answer for one differs between backends.
  const auto pathString = std::string{ path };
  auto       info       = SDL_PathInfo{};
  if ( SDL_GetStoragePathInfo( storage->get(), pathString.c_str(), &info ) && info.type == SDL_PATHTYPE_DIRECTORY ) return {};

  if ( !SDL_CreateStorageDirectory( storage->get(), pathString.c_str() ) )
    return std::unexpected{ std::format( "Could not create the directory {}: {}", path, SDL_GetError() ) };

  if ( !SDL_CloseStorage( storage->release() ) )
    return std::unexpected{ std::format( "Could not commit creating the directory {}: {}", path, SDL_GetError() ) };
  return {};
}

std::vector<std::string> SDLStorage::ListFiles( std::string_view directory ) {
  auto       files   = std::vector<std::string>{};
  const auto storage = Open( organisation_, application_ );
  if ( storage ) CollectFiles( storage->get(), std::string{ directory }, files );
  return files;
}

}
