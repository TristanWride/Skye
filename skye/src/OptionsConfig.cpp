#include "skye/OptionsConfig.hpp"

#include <cstddef>
#include <format>
#include <optional>
#include <span>

namespace skye {

std::vector<std::string> LoadOptions( Options & options, const ConfigHandler & config ) {
  auto messages = std::vector<std::string>{ config.Problems().begin(), config.Problems().end() };

  const std::span<const OptionDescriptor> descriptors = options.Descriptors();
  for ( const ConfigPair & pair : config.Pairs() ) {
    const std::optional<OptionID> option = FindOption( options, pair.key );
    if ( !option ) {
      messages.push_back( std::format( "Saved options '{}': ignoring unknown option '{}'.", config.Name(), pair.key ) );
      continue;
    }

    const std::optional<OptionValue> value = ParseOptionValue( descriptors[*option], pair.value );
    if ( !value ) {
      messages.push_back( std::format( "Saved options '{}': ignoring '{}' for option '{}', which is not a value it takes here; using the default.", config.Name(), pair.value, pair.key ) );

      // A choice saved by key can name one this device does not offer, or a later version dropped.
      options.Set( *option, descriptors[*option].defaultValue );
      continue;
    }
    options.Set( *option, *value );
  }
  return messages;
}

std::expected<void, std::string> SaveOptions( const Options & options, ConfigHandler & config ) {
  auto                                    pairs       = std::vector<ConfigPair>{};
  const std::span<const OptionDescriptor> descriptors = options.Descriptors();
  for ( size_t option = 0; option < descriptors.size(); ++option ) {
    const OptionDescriptor & descriptor = descriptors[option];
    const OptionValue        value      = options.Get( static_cast<OptionID>( option ) );
    if ( value == descriptor.defaultValue ) continue;

    pairs.push_back( ConfigPair{ .key = descriptor.text.key, .value = FormatOptionValue( descriptor, value ) } );
  }
  return config.Write( pairs );
}

std::expected<void, std::string> RestoreDefaultOptions( Options & options, ConfigHandler & config ) {
  ResetOptions( options );
  return config.Remove();
}

}
