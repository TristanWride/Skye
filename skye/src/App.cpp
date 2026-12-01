#include "skye/App.hpp"

#include <utility>

namespace skye {

namespace {

/// Returns the identity, made on first use so that registrations from other files' static initialisers, which run in
/// no set order, always find it constructed.
[[nodiscard]] AppIdentity & Identity() {
  static auto identity = AppIdentity{};
  return identity;
}

}

AppIdentityRegistration::AppIdentityRegistration( AppIdentity identity ) {
  Identity() = std::move( identity );
}

const AppIdentity & GetAppIdentity() {
  return Identity();
}

}
