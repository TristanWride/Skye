#include "skye/OptionsStore.hpp"

#include "skye/Ini.hpp"

#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <utility>

namespace skye {

OptionsStore::OptionsStore( Storage & storage, std::string path, std::string section, Options & options )
  : file_{ storage, std::move( path ) }
  , section_{ std::move( section ) }
  , options_{ options } {
  ValidateIniSection( section_ );
}

Options & OptionsStore::GetOptions() noexcept {
  return options_;
}

const std::string & OptionsStore::Path() const noexcept {
  return file_.Path();
}

const std::string & OptionsStore::Section() const noexcept {
  return section_;
}

std::vector<std::string> OptionsStore::Load() {
  ResetOptions( options_ );

  IniParseResult result   = file_.Read();
  auto           messages = std::vector<std::string>{};
  for ( const IniProblem & problem : result.problems )
    messages.push_back( std::format( "{}:{}: {}", file_.Path(), problem.line, problem.message ) );

  const IniDocument::Section * section = result.document.FindSection( section_ );
  if ( section == nullptr ) return messages;

  const std::span<const OptionDescriptor> descriptors = options_.Descriptors();
  for ( const IniDocument::Entry & entry : section->entries ) {
    const std::optional<OptionID> option = FindOption( options_, entry.key );
    if ( !option ) {
      messages.push_back( std::format( "{} [{}]: ignoring unknown option '{}'.", file_.Path(), section_, entry.key ) );
      continue;
    }

    const std::optional<OptionValue> value = ParseOptionValue( descriptors[*option], entry.value );
    if ( !value ) {
      messages.push_back( std::format( "{} [{}]: ignoring '{}' for option '{}', which is not a value it takes here; keeping the default.", file_.Path(), section_, entry.value, entry.key ) );
      continue;
    }
    options_.Set( *option, *value );
  }
  return messages;
}

std::expected<void, std::string> OptionsStore::Save() {
  auto                                    section     = IniDocument::Section{ .name = section_, .entries = {} };
  const std::span<const OptionDescriptor> descriptors = options_.Descriptors();
  for ( size_t option = 0; option < descriptors.size(); ++option ) {
    const OptionDescriptor & descriptor = descriptors[option];
    section.entries.push_back( IniDocument::Entry{ .key = descriptor.text.key, .value = FormatOptionValue( descriptor, options_.Get( static_cast<OptionID>( option ) ) ) } );
  }
  return file_.WriteSection( section );
}

std::expected<void, std::string> OptionsStore::RestoreDefaults() {
  ResetOptions( options_ );
  return file_.Remove();
}

}
