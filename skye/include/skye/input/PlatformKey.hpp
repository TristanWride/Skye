#pragma once

namespace skye {

namespace sdl {

class SDLAppRunner;

}

namespace testing {

class InputDriver;

}

}

namespace skye::input {

/// Passkey for InputSystem's platform-facing functions, EventHandler() and PollStates(). Only Skye's app runner and
/// skye::testing::InputDriver can make one, so game code cannot drive the input system itself: the runner hands it
/// every platform event and polls the states once per frame. Tests drive it through testing::InputDriver.
class PlatformKey {
  friend class skye::sdl::SDLAppRunner;
  friend class skye::testing::InputDriver;

private:
  explicit PlatformKey() = default;
};

}
