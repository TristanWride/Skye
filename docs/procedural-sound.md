# Procedural sound generation with SDL3

This guide explains how to synthesise sound in code (no recorded samples) and play it through SDL3's audio API. It is written for an experienced C++ programmer with a strong maths and graphics background and little audio DSP experience. It tries to explain every SDL object, every call and every DSP step, and to say *why* it exists, not only what it does.

It is a guide, not engine code: nothing here is implemented in Skye yet. Chapter 9 is an explicit design proposal for how an audio system could fit the engine.

## Conventions

- **[Requirement]** marks something the platform, SDL or the mathematics forces on you. Break it and the result is wrong, glitchy or undefined.
- **[Design choice]** marks something that is a reasonable default but has real alternatives; the alternatives and trade-offs are stated.
- SDL names and behaviour were checked against the SDL headers vendored in this repository (SDL 3.4 series, `external/SDL/include/SDL3`), and, where the headers are silent, against SDL's own audio source under `external/SDL/src/audio`. Where something comes from general knowledge rather than from those files, the text says so.
- Every `cpp` code block is C++23, and **all of them together form one translation unit, in document order**. The first block (chapter 2) holds the includes and shared constants; later blocks rely on earlier ones. The style is close to Skye's `STYLE.md` (PascalCase functions, `camelCase` locals, `name_` members, spaces inside parentheses) but optimised for reading: Doxygen comments are replaced by short `//` notes, and small definitions live next to their declarations. Blocks that are not meant to compile (diagrams, shell commands, pseudo-code) use other fence languages.
- Sample rate is written `fs`, frequency `f`, and time in samples `n`. Angles are in radians.

## Contents

1. [The big picture](#1-the-big-picture)
2. [Digital audio fundamentals](#2-digital-audio-fundamentals)
3. [SDL3 audio, object by object](#3-sdl3-audio-object-by-object)
   1. [The audio subsystem](#31-the-audio-subsystem)
   2. [Audio drivers](#32-audio-drivers)
   3. [Audio devices (`SDL_AudioDeviceID`)](#33-audio-devices-sdl_audiodeviceid)
   4. [`SDL_AudioSpec` and `SDL_AudioFormat`](#34-sdl_audiospec-and-sdl_audioformat)
   5. [`SDL_AudioStream`](#35-sdl_audiostream)
   6. [The stream callback](#36-the-stream-callback)
   7. [Pausing and resuming](#37-pausing-and-resuming)
   8. [`SDL_LockAudioStream`](#38-sdl_lockaudiostream)
   9. [Device events](#39-device-events)
   10. [The postmix callback](#310-the-postmix-callback)
   11. [Loading WAV files](#311-loading-wav-files)
   12. [Putting it together](#312-putting-it-together-a-renderer-and-an-output)
4. [DSP building blocks](#4-dsp-building-blocks)
   1. [Phase accumulators](#41-phase-accumulators)
   2. [Oscillators and aliasing](#42-oscillators-and-aliasing)
   3. [Band-limited oscillators: PolyBLEP, wavetables, BLIT](#43-band-limited-oscillators-polyblep-wavetables-blit)
   4. [Noise and PRNGs](#44-noise-and-prngs)
   5. [Pitch, MIDI notes and frequency](#45-pitch-midi-notes-and-frequency)
   6. [Envelopes (ADSR)](#46-envelopes-adsr)
   7. [Filters](#47-filters)
   8. [Modulation: LFOs, FM, ring and amplitude modulation](#48-modulation-lfos-fm-ring-and-amplitude-modulation)
   9. [Parameter smoothing](#49-parameter-smoothing)
   10. [Click-free starts and stops](#410-click-free-starts-and-stops)
5. [Voices, mixing and the output stage](#5-voices-mixing-and-the-output-stage)
   1. [Voices, allocation and stealing](#51-voices-allocation-and-stealing)
   2. [Panning laws](#52-panning-laws)
   3. [Mixing and gain staging](#53-mixing-and-gain-staging)
   4. [Soft clipping and limiting](#54-soft-clipping-and-limiting)
6. [Delay-based effects](#6-delay-based-effects)
7. [A parametric sound-effect generator](#7-a-parametric-sound-effect-generator)
8. [Threading: getting commands to the audio thread](#8-threading-getting-commands-to-the-audio-thread)
9. [Fitting it into Skye (design proposal)](#9-fitting-it-into-skye-design-proposal)
10. [Debugging and verification](#10-debugging-and-verification)
11. [Glossary](#11-glossary)
12. [Further reading](#12-further-reading)

---

## 1. The big picture

A procedural sound is a function from time to a number. Every `1/fs` seconds the hardware needs one more number per speaker; your code computes it. Everything else in this guide is either *how to compute good numbers* (DSP, chapters 4-7) or *how to deliver them on time to the hardware* (SDL, chapters 3 and 8).

```text
 game thread (Skye, single-threaded)                SDL audio thread (owned by SDL)
 -----------------------------------                -----------------------------------
 gameplay -> "play JUMP, pan -0.3"                  device wants N more frames
        |                                                     |
        v  command queue (SPSC, lock-free)                    v
 [ AudioSystem ] ---------------------------------> [ stream callback ]
                                                              |
                                                    drain commands, start/stop voices
                                                              |
                                                    for each voice: oscillator -> filter
                                                       -> envelope -> pan -> accumulate
                                                              |
                                                    master gain -> soft clip / limiter
                                                              |
                                          SDL_PutAudioStreamData ( float, stereo, fs )
                                                              |
                                        SDL_AudioStream: convert format / resample / gain
                                                              |
                                            mixed with other bound streams on the device
                                                              |
                                              driver (WASAPI, DirectSound, ...) -> speakers
```

Three facts shape the whole design:

1. **The deadline is hard.** If the next buffer is not ready when the device needs it, the device plays silence (SDL fills what you did not supply with silence) and the listener hears a click or dropout. There is no "next frame, then". This is why the audio path must not block, allocate, or throw.
2. **Audio runs on its own thread.** SDL pulls from your code on a thread it owns. Anything shared with the game thread needs deliberate synchronisation (chapter 8).
3. **Sound is continuous, games are discrete.** A game updates at 60 Hz; audio at 48 000 Hz. Smooth parameters (volume, pitch, filter cutoff) must be interpolated *per sample*, or you hear 60 Hz stair-steps ("zipper noise", section 4.9).

---

## 2. Digital audio fundamentals

### Sampling, the sample rate and Nyquist

A digital signal is a sequence `x[n] = x(n / fs)`, a continuous signal sampled `fs` times per second. This guide uses **`fs = 48 000` Hz** **[Design choice]**: it is the native rate of most current hardware and of web audio, so SDL usually has nothing to resample. 44 100 Hz is the other common rate; the code works with either because `fs` is a constant in one place.

The **Nyquist frequency** is `fs / 2` (24 kHz here). A sampled signal can represent frequencies below it. A component *above* it is not lost: it folds back (**aliases**) to `|f - k * fs|` for the integer `k` that brings it below Nyquist. A 30 kHz sine at `fs = 48 kHz` becomes an 18 kHz sine. This is the origin of the most important rule in synthesis: **never generate partials above Nyquist**, because they come back as inharmonic whine (section 4.2). The same fold-back applies to any non-linear processing (clipping, FM, ring modulation) that creates new frequencies.

### Frames, samples, channels, interleaving

- A **sample** is one number: one channel at one instant.
- A **sample frame** (or just **frame**) is one sample for *every* channel at the same instant. Stereo has 2 samples per frame.
- Data is **interleaved**: `L0 R0 L1 R1 L2 R2 ...`. A buffer of `N` stereo float frames has `2 * N` floats and `8 * N` bytes. (The alternative, **planar**, stores all of `L`, then all of `R`; SDL accepts planar input through `SDL_PutAudioStreamPlanarData` but its native layout is interleaved.)
- SDL's API counts **bytes** (`len`, `additional_amount`, `SDL_GetAudioStreamQueued`) while DSP code thinks in **frames**. The macro `SDL_AUDIO_FRAMESIZE( spec )` (bytes per frame = bytes per sample x channels) is the bridge. Mixing the two up is the most common first bug (an `8x` or `2x` length error).
- Channel order for 1 to 8 channels is fixed by SDL (mono `FRONT`; stereo `FL, FR`; 5.1 `FL, FR, FC, LFE, BL, BR`; ...). This guide outputs stereo.

### Float samples, range and headroom

SDL supports 8/16/32-bit integer and 32-bit float samples. This guide synthesises in **`float`, nominal range `[-1, 1]`** **[Design choice]**: floating point has 24 bits of mantissa at every level (no overflow while mixing, no rounding noise at low volumes) and no integer-conversion code to write.

- `1.0` is **0 dBFS** (full scale); the final conversion to the device's format (and ultimately the DAC) cannot represent anything beyond that range, so it is clipped or saturated, and hard clipping is a harsh distortion. Only the *final* output has to be in range. Intermediate values may exceed 1: that spare range is **headroom**.
- **Decibels** relate amplitude to loudness-like scales: `dB = 20 * log10( g )`, so `g = 10^(dB / 20)`. Memorise: `-6 dB ~ 0.5`, `-3 dB ~ 0.707`, `-12 dB ~ 0.25`, `-20 dB = 0.1`. Perception is roughly logarithmic: halving the *amplitude* is only "a bit quieter", so volume sliders should act on gain through a curve (for example `gain = slider^2` or `slider^3`), not linearly.
- Uncorrelated signals add in power: `N` equally loud unrelated voices peak around `sqrt( N )` times one voice; identical (correlated) voices add `N` times. Gain staging (section 5.3) budgets for this.

### Latency and buffers

Audio is delivered in buffers of `B` frames. SDL's default buffer for a device at 48 kHz is **1024 frames = 21.3 ms** (`SDL_GetDefaultSampleFramesFromFreq` in SDL's source returns 512 for rates up to 22 050, 1024 up to 48 000, 2048 up to 96 000, otherwise 4096; the hint `SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES` overrides it, and platforms may adjust or ignore it). Output latency is at least one buffer, plus whatever the OS adds, plus any queue you keep. Smaller buffers lower latency and raise the risk of underrun (the callback must finish faster). 20-40 ms feels instantaneous for game sound effects.

### The shared prelude

The first code block of the guide: includes, global constants and a failure helper. In Skye you would use `util::Fail` (which throws, or aborts when exceptions are disabled); the sketch uses a stand-in with the same observable behaviour for a build without exceptions.

```cpp
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <complex>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace skye::audio {

inline constexpr int   SAMPLE_RATE = 48000;      // [Design choice] fs, in sample frames per second.
inline constexpr int   CHANNELS    = 2;          // Stereo, interleaved.
inline constexpr float PI          = std::numbers::pi_v<float>;
inline constexpr float TAU         = 2.0f * PI;
inline constexpr float NYQUIST     = 0.5f * static_cast<float>( SAMPLE_RATE );

// Stand-in for skye::util::Fail. Never returns, never throws.
[[noreturn]] inline void Fail( const char * what ) {
  SDL_Log( "%s failed: %s", what, SDL_GetError() );
  std::abort();
}

// Free an SDL-allocated block (SDL_GetAudioPlaybackDevices, SDL_LoadWAV, ...) with SDL_free.
struct SDLFree {
  void operator()( void * p ) const noexcept { SDL_free( p ); }
};

}
```

---

## 3. SDL3 audio, object by object

SDL3 audio has one central idea (from the header's own overview): **everything is an `SDL_AudioStream`**. You open a *device*, create *streams*, **bind** streams to the device, and put audio data into the streams; when the device needs data it pulls from every bound stream, mixes them, and plays the result. There is no global "audio callback" as in SDL2; the nearest equivalent is a callback attached to a stream.

```text
 your code ---Put--->  SDL_AudioStream  --\
 your code ---Put--->  SDL_AudioStream  ---+--> logical device --\
 callback  ---Put--->  SDL_AudioStream  --/                      +--> physical device --> driver --> speakers
                                           logical device 2 ----/
 (each stream converts format/channels/rate from what you give it to what the device wants)
```

Each subsection below uses the same six headings: what it is, how it is acquired, how it is used, what it depends on, how it is debugged, how it is cleaned up. Section 3.12 assembles the pieces into a working renderer-plus-output pair that later chapters reuse.

### 3.1 The audio subsystem

#### What it is
SDL is split into subsystems that are initialised separately. `SDL_INIT_AUDIO` is the audio one. It loads an audio *driver* (3.2), enumerates the output and input devices, and starts the machinery that notifies you of hot-plugged devices. Nothing in the audio API works before it is initialised: for example `SDL_OpenAudioDevice` fails with "Audio subsystem is not initialized" (this message is in SDL's source). The header notes that `SDL_INIT_AUDIO` implies `SDL_INIT_EVENTS`.

#### How it's created / acquired
`SDL_Init( SDL_INIT_AUDIO )` initialises SDL and the subsystem in one call; `SDL_InitSubSystem( SDL_INIT_AUDIO )` adds it to an already initialised SDL. Both return `bool` (`true` on success; on failure read `SDL_GetError()`). Skye initialises each subsystem it needs separately through `SDL_InitSubSystem` (see `SDLWindowManager.cpp`, which does the same for `SDL_INIT_VIDEO`), so an audio system should do likewise and own that subsystem with a small RAII object. Calls are reference-counted: each successful `SDL_InitSubSystem` must be matched by one `SDL_QuitSubSystem`. Set any hint that must precede initialisation (notably `SDL_HINT_AUDIO_DRIVER`, 3.2) *before* this call.

Failure handling **[Design choice]**: a machine with no usable audio output (a CI runner, a server, a broken driver) is not a reason for a game to die. The sketch below treats failure as fatal for brevity (`Fail`), but chapter 9 proposes that the engine fall back to a silent implementation instead.

```cpp
namespace skye::audio {

// Owns one reference to SDL's audio subsystem.
class AudioSubsystem {
public:
  explicit AudioSubsystem() {
    if ( !SDL_InitSubSystem( SDL_INIT_AUDIO ) )
      Fail( "SDL_InitSubSystem( SDL_INIT_AUDIO )" );
  }
  ~AudioSubsystem() { SDL_QuitSubSystem( SDL_INIT_AUDIO ); }

  AudioSubsystem( const AudioSubsystem & )             = delete;
  AudioSubsystem & operator=( const AudioSubsystem & ) = delete;
};

}
```

#### How it's used
You rarely call anything on "the subsystem" itself. Its presence is what makes `SDL_GetAudioPlaybackDevices`, `SDL_OpenAudioDevice` and friends legal, and what causes `SDL_EVENT_AUDIO_DEVICE_*` events to be generated (3.9). The events subsystem must be pumped (`SDL_PollEvent` or `SDL_PumpEvents`) for those events to arrive.

#### What it depends on
- SDL itself, and (through `SDL_INIT_EVENTS`) the event system.
- An OS audio facility: WASAPI or DirectSound on Windows, CoreAudio, ALSA/PulseAudio/PipeWire, and so on (3.2).
- It must outlive every device, stream and callback: destroy those first.

#### How it's debugged
- A failing `SDL_InitSubSystem` has a readable `SDL_GetError()` message; log it.
- `SDL_GetCurrentAudioDriver()` returns the name of the driver that initialised, or `NULL` if the subsystem is not initialised. Log it at start-up; it is the first thing to check in any bug report ("which driver was this?").
- Raise SDL's own audio logging with `SDL_SetLogPriorities( SDL_LOG_PRIORITY_DEBUG )`, or without recompiling by setting the hint/environment variable `SDL_LOGGING` (for example `SDL_LOGGING=audio=debug`; the format is a comma-separated `category=level` list, with categories including `audio` and levels `verbose`, `debug`, `info`, `warn`, `error`).
- Common mistake: expecting audio device events without ever pumping the event queue.

#### How it's cleaned up
`SDL_QuitSubSystem( SDL_INIT_AUDIO )` once per successful init, **after** all streams and devices have been destroyed/closed (in C++: declare the subsystem object first, so it is destroyed last). When the last reference goes, SDL shuts the driver down and closes any device you forgot.

### 3.2 Audio drivers

#### What it is
An **audio driver** (SDL calls it a backend) is SDL's adapter to one OS audio API. On Windows the real ones are `wasapi` and `directsound`; `dummy` (discards audio, simulating real time) and `disk` (writes the audio to a file) are test drivers. SDL tries drivers in a built-in order and uses the first that initialises; the test drivers are flagged "demand only" in SDL's source, so they are used only when you ask for them by name.

#### How it's created / acquired
You do not create one: `SDL_InitSubSystem( SDL_INIT_AUDIO )` picks it. To force one, set the hint `SDL_HINT_AUDIO_DRIVER` (environment variable `SDL_AUDIO_DRIVER`) **before** initialising audio, for example `SDL_SetHint( SDL_HINT_AUDIO_DRIVER, "dummy" )` or `set SDL_AUDIO_DRIVER=disk` in the shell. `SDL_GetNumAudioDrivers()` and `SDL_GetAudioDriver( index )` list the drivers compiled into this SDL build; `SDL_GetCurrentAudioDriver()` names the active one.

```cpp
namespace skye::audio {

// Logs which audio drivers this SDL build contains and which one is active.
void LogAudioDrivers() {
  for ( int i = 0; i < SDL_GetNumAudioDrivers(); ++i )
    SDL_Log( "audio driver %d: %s", i, SDL_GetAudioDriver( i ) );

  const char * current = SDL_GetCurrentAudioDriver();
  SDL_Log( "active audio driver: %s", current ? current : "(none)" );
}

}
```

#### How it's used
Normally invisible. Three deliberate uses:
- `dummy` for automated tests and headless machines: devices exist, callbacks run at simulated real time, nothing is heard (`SDL_HINT_AUDIO_DUMMY_TIMESCALE` changes the speed; 0 runs as fast as possible).
- `disk` to capture exactly what the device would have played: the raw output goes to `sdlaudio.raw` (override with `SDL_HINT_AUDIO_DISK_OUTPUT_FILE`), at real time unless `SDL_HINT_AUDIO_DISK_TIMESCALE` is changed (set it to `0` to render faster than real time). The file is headerless PCM in the negotiated device format (log `SDL_GetAudioDeviceFormat`, 3.3), which Audacity imports via "Raw data".
- Forcing `directsound` versus `wasapi` to tell whether a glitch is in your code or the driver.

#### What it depends on
The OS API it wraps and its runtime libraries. The hint must be set before audio initialisation; it is read once.

#### How it's debugged
Compare drivers (`SDL_AUDIO_DRIVER=directsound` versus `wasapi`) when behaviour is device-specific. If the output is correct under `disk` but wrong on a real device, the bug is in the delivery path (latency, format, device); if it is wrong under `disk` too, the bug is in your synthesis.

#### How it's cleaned up
With the subsystem (3.1).

### 3.3 Audio devices (`SDL_AudioDeviceID`)

#### What it is
`SDL_AudioDeviceID` is a `Uint32` handle for an audio device. There are two kinds, and the distinction matters:

- A **physical device** is a real piece of hardware as the OS reports it (speakers, headphones, a USB DAC). Each has an ID from `SDL_GetAudioPlaybackDevices` (or `SDL_GetAudioRecordingDevices`).
- A **logical device** is what you actually get when you *open* a device: a private handle onto the physical one. Several logical devices can share one physical device, with SDL mixing them together behind the scenes and opening the OS device only once. Different parts of a program (a game, a voice chat library, a middleware mixer) can therefore open the same speakers without interfering with each other. A logical device has its own pause state and its own gain (`SDL_SetAudioDeviceGain`).

Two special IDs exist: `SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK` (`0xFFFFFFFF`) and `SDL_AUDIO_DEVICE_DEFAULT_RECORDING` (`0xFFFFFFFE`). If you open the *default* playback device, SDL follows the user: when the system default changes (headphones plugged in, default unplugged), SDL migrates your logical device to the new hardware and keeps playing. Open a specific physical ID only if you have a reason (an audio settings menu).

The device has a **format** (`SDL_AudioSpec`: sample format, channels, sample rate) and a **buffer size** in frames (chapter 2, "Latency and buffers").

#### How it's created / acquired
```text
SDL_AudioDeviceID SDL_OpenAudioDevice( SDL_AudioDeviceID devid, const SDL_AudioSpec * spec );
```
- `devid`: `SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK` for normal game audio, or an ID from the enumeration.
- `spec`: the format your app *intends to supply*. This is only a **hint** about the device configuration: SDL may open the hardware in another format, and streams convert for you. `NULL` means "choose reasonable defaults". Typical value here: `{ SDL_AUDIO_F32, 2, 48000 }`.
- Returns a new logical device ID, or `0` on failure (read `SDL_GetError()`).
- A freshly opened device has **no streams bound**, so nothing plays yet; and unlike SDL2 it starts *unpaused*.

If you want one object that opens the device, creates a stream and binds it, use `SDL_OpenAudioDeviceStream` (3.5); that is this guide's main path. The explicit open/create/bind form is needed when you want several streams on one device, or a device-level gain on a device you manage.

Enumeration and queries:
- `SDL_GetAudioPlaybackDevices( int * count )` returns a newly allocated array of IDs (free it with `SDL_free`), or `NULL` on failure.
- `SDL_GetAudioDeviceName( id )`: human-readable name; `NULL` on error.
- `SDL_GetAudioDeviceFormat( id, &spec, &sampleFrames )`: for an *unopened* device, its preferred format; for an opened one, the format in use. `sampleFrames` (may be `NULL`) is the device buffer size in frames; convert to milliseconds with `ms = frames * 1000 / spec.freq`. Passing `SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK` asks about the system default before you open it.
- `SDL_IsAudioDevicePhysical( id )` / `SDL_IsAudioDevicePlayback( id )` classify an ID.

```cpp
namespace skye::audio {

// Logs every playback device with its preferred format and buffer size.
void LogPlaybackDevices() {
  int count = 0;
  auto ids  = std::unique_ptr<SDL_AudioDeviceID[], SDLFree>{ SDL_GetAudioPlaybackDevices( &count ) };
  if ( !ids ) Fail( "SDL_GetAudioPlaybackDevices" );

  for ( int i = 0; i < count; ++i ) {
    auto spec   = SDL_AudioSpec{};
    int  frames = 0;
    if ( !SDL_GetAudioDeviceFormat( ids[i], &spec, &frames ) ) continue;

    const char * name = SDL_GetAudioDeviceName( ids[i] );
    SDL_Log( "playback device %u '%s': %s, %d ch, %d Hz, buffer %d frames (%d ms)",
             static_cast<unsigned>( ids[i] ), name ? name : "?", SDL_GetAudioFormatName( spec.format ),
             spec.channels, spec.freq, frames, frames * 1000 / spec.freq );
  }
}

}
```

#### How it's used
- **Pause / resume** a logical device (3.7) to freeze all audio on it without unbinding streams.
- `SDL_SetAudioDeviceGain( devid, gain )` / `SDL_GetAudioDeviceGain`: a master volume for everything on this *logical* device (physical devices refuse it). `1.0` is unchanged, `0.0` silence. It is applied together with each stream's own gain.
- `SDL_BindAudioStream( devid, stream )` attaches a stream (3.5).
- `SDL_GetAudioStreamDevice( stream )` returns the device a stream is bound to (or `0`).
- `SDL_SetAudioPostmixCallback` taps the final mix (3.10).

#### What it depends on
The audio subsystem and a driver (3.1, 3.2). The *physical* device must exist; if it disappears (unplugged), SDL marks your logical device as a "zombie": it keeps consuming data so your callbacks keep running, but nothing is played, and an `SDL_EVENT_AUDIO_DEVICE_REMOVED` event is sent (3.9). Devices opened as the *default* are instead migrated to the new default.

#### How it's debugged
- Log the device name, driver and the format from `SDL_GetAudioDeviceFormat` after opening. A wrong sample rate or channel count shows up here first.
- `SDL_OpenAudioDevice` returning `0`: read `SDL_GetError()`. Typical causes are a stale device ID, no devices at all, or a driver problem.
- "Works on my machine" differences are usually the *device format* (44.1 versus 48 kHz, stereo versus 5.1). Since SDL converts, your code keeps working, but a rate mismatch makes SDL resample on every callback, so check CPU use.

#### How it's cleaned up
`SDL_CloseAudioDevice( devid )` for each device opened with `SDL_OpenAudioDevice`. It may block briefly while the hardware plays out pending audio so the last buffer is not cut off. It must come **after** the streams bound to it are unbound/destroyed (destroying a stream unbinds it). A device opened implicitly by `SDL_OpenAudioDeviceStream` is closed for you when that stream is destroyed.

Here is the explicit form (not used by the rest of the guide, but it is the same object graph spelled out):

```cpp
namespace skye::audio {

struct StreamDeleter {
  void operator()( SDL_AudioStream * stream ) const noexcept { SDL_DestroyAudioStream( stream ); }
};
using StreamPtr = std::unique_ptr<SDL_AudioStream, StreamDeleter>;

// Device + one bound stream, assembled by hand. `callback` is explained in 3.6.
class ManualOutput {
private:
  AudioSubsystem    subsystem_;
  SDL_AudioDeviceID device_{ 0 };
  StreamPtr         stream_;

public:
  explicit ManualOutput( SDL_AudioStreamCallback callback, void * userdata ) {
    const auto spec = SDL_AudioSpec{ SDL_AUDIO_F32, CHANNELS, SAMPLE_RATE };

    device_ = SDL_OpenAudioDevice( SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec );
    if ( device_ == 0 ) Fail( "SDL_OpenAudioDevice" );

    // Input format = ours. Output format left unset (NULL): binding fills it in from the device.
    stream_.reset( SDL_CreateAudioStream( &spec, nullptr ) );
    if ( !stream_ ) Fail( "SDL_CreateAudioStream" );

    if ( !SDL_SetAudioStreamGetCallback( stream_.get(), callback, userdata ) )
      Fail( "SDL_SetAudioStreamGetCallback" );
    if ( !SDL_BindAudioStream( device_, stream_.get() ) ) Fail( "SDL_BindAudioStream" );
    // The device was opened unpaused, so audio flows as soon as the stream is bound.
  }

  ~ManualOutput() {
    stream_.reset(); // Unbinds, then frees. The callback cannot run afterwards.
    SDL_CloseAudioDevice( device_ );
  }

  ManualOutput( const ManualOutput & )             = delete;
  ManualOutput & operator=( const ManualOutput & ) = delete;
};

}
```

### 3.4 `SDL_AudioSpec` and `SDL_AudioFormat`

#### What it is
`SDL_AudioSpec` describes a stream of PCM audio:

```text
struct SDL_AudioSpec { SDL_AudioFormat format; int channels; int freq; };
```
- `format`: how each *sample* is stored. Formats are bit fields (`SDL_AUDIO_MASK_*`): bit size, float/int, signed, endianness. The named values are `SDL_AUDIO_U8`, `SDL_AUDIO_S8`, `SDL_AUDIO_S16LE/BE`, `SDL_AUDIO_S32LE/BE`, `SDL_AUDIO_F32LE/BE`, plus the host-endian aliases `SDL_AUDIO_S16`, `SDL_AUDIO_S32`, `SDL_AUDIO_F32`. We use **`SDL_AUDIO_F32`**: 32-bit IEEE float, nominal range `[-1, 1]`.
- `channels`: 1 mono, 2 stereo, up to 8; order fixed by SDL (chapter 2).
- `freq`: the sample rate in **frames per second** (not samples).

Why the type exists at all: an `SDL_AudioStream` converts between two specs, so each end carries one.

#### How it's created / acquired
A plain aggregate you fill in: `SDL_AudioSpec{ SDL_AUDIO_F32, 2, 48000 }` (field order `format, channels, freq`). Or you receive one: `SDL_GetAudioDeviceFormat`, `SDL_GetAudioStreamFormat`, `SDL_LoadWAV`. SDL's defaults, when you pass `NULL` or leave things unset, come from the hints `SDL_HINT_AUDIO_FORMAT`, `SDL_HINT_AUDIO_CHANNELS`, `SDL_HINT_AUDIO_FREQUENCY` and built-in fallbacks (in this SDL's source: signed 16-bit, 2 channels, 44 100 Hz). Do not rely on defaults: state your spec.

#### How it's used
- `SDL_AUDIO_BYTESIZE( format )`, `SDL_AUDIO_BITSIZE`, `SDL_AUDIO_ISFLOAT`, ... query a format; `SDL_AUDIO_FRAMESIZE( spec )` gives bytes per frame; `SDL_GetAudioFormatName( format )` gives a loggable string; `SDL_GetSilenceValueForFormat( format )` gives the byte value that means silence (0 for signed and float formats, `0x80` for `U8`).
- All frame/byte conversions in this guide go through one constant, so they cannot disagree with the spec:

```cpp
namespace skye::audio {

inline constexpr SDL_AudioSpec OUTPUT_SPEC{ SDL_AUDIO_F32, CHANNELS, SAMPLE_RATE };

inline constexpr int FRAME_BYTES = static_cast<int>( SDL_AUDIO_FRAMESIZE( OUTPUT_SPEC ) );
static_assert( FRAME_BYTES == CHANNELS * static_cast<int>( sizeof( float ) ) );

}
```

#### What it depends on
Nothing at runtime; it is data. It *constrains* everything it is attached to: a stream's `Put` data must be in the stream's current input spec, byte for byte.

#### How it's debugged
The classic format bugs, with their sound:
- Writing `float` data to a stream declared `SDL_AUDIO_S16`: loud, harsh, broken noise (the float bytes are being read as integers).
- Declaring stereo but writing mono (or the reverse): the sound plays at double speed and one octave up, or half speed and an octave down, because frames are mis-sized.
- Declaring 44 100 but generating at 48 000: the pitch is off by a factor `48 / 44.1` (about 1.5 semitones) and durations stretch.
- Byte/frame confusion: passing a frame count as `len`: only a fraction of the buffer plays, repeating (a stutter).

Log the spec you request *and* the one `SDL_GetAudioStreamFormat` / `SDL_GetAudioDeviceFormat` report.

#### How it's cleaned up
Nothing; it is a value.

### 3.5 `SDL_AudioStream`

#### What it is
An `SDL_AudioStream` is a **converting FIFO queue** of audio. You `Put` bytes in at one format (the "source" or input spec); SDL hands them to the consumer at another (the "destination" or output spec), converting sample format, channel count and sample rate (with resampling) as needed, and applying a gain. It accepts any amount of data per call, and the input format may even change mid-stream, with data already queued still treated in its original format.

For playback, the consumer is the audio device: you bind the stream, and the device pulls from it whenever it needs a buffer. Because the pulling happens on SDL's audio thread, the stream is also the synchronisation point between your thread and that one (it has an internal mutex).

Two important facts about its design, both from the header:
- `SDL_PutAudioStreamData` **only copies** your unconverted bytes into the queue. All conversion happens later, in `SDL_GetAudioStreamData`, on the consumer side (for a bound playback stream: on the audio thread, when the device wants data). Hence producing in the device's native format avoids conversion cost entirely.
- A bound stream's *device-side* format is owned by the device and cannot be changed by you (attempts are silently ignored); the other side can (`SDL_SetAudioStreamFormat`).

#### How it's created / acquired
Two ways.

**1. Simplified: device and stream in one call (this guide's main path).**
```text
SDL_AudioStream * SDL_OpenAudioDeviceStream( SDL_AudioDeviceID devid, const SDL_AudioSpec * spec,
                                             SDL_AudioStreamCallback callback, void * userdata );
```
- It opens a logical device (`devid`: normally `SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK`), creates a stream, binds it, and, if `callback` is non-`NULL`, installs it as the stream's *get* callback (3.6).
- `spec` is *your side* of the stream (what you will `Put`). `NULL` lets SDL choose; you can read it back with `SDL_GetAudioStreamFormat`. We pass `OUTPUT_SPEC`.
- **The device starts paused** (unlike the explicit path), so you must call `SDL_ResumeAudioStreamDevice( stream )` to start. This lets you finish set-up before the callback first fires.
- Destroying the stream also closes the device it opened. The binding cannot be changed.
- Returns `NULL` on failure (`SDL_GetError()`).

**2. Explicit.**
```text
SDL_AudioStream * SDL_CreateAudioStream( const SDL_AudioSpec * src_spec, const SDL_AudioSpec * dst_spec );
bool SDL_BindAudioStream( SDL_AudioDeviceID devid, SDL_AudioStream * stream );
bool SDL_BindAudioStreams( SDL_AudioDeviceID devid, SDL_AudioStream * const * streams, int num_streams );
```
Create with your input spec and a `NULL` output spec (binding fills the device side in); bind to an opened logical device. `SDL_BindAudioStreams` binds several atomically so they start in sync. A stream can be bound to only one device at a time; unbind with `SDL_UnbindAudioStream( s )` / `SDL_UnbindAudioStreams` first to move it. See `ManualOutput` in 3.3.

Streams can also run **unbound** as pure converters (create with two specs, `Put`, then `SDL_GetAudioStreamData`).

#### How it's used
The calls that matter for synthesis:

| Call | Purpose |
|---|---|
| `SDL_PutAudioStreamData( stream, buf, len )` | Append `len` **bytes** in the stream's input format. Thread-safe. Returns `false` on failure (for example out of memory). Copies the data, so the buffer can be reused immediately. |
| `SDL_PutAudioStreamDataNoCopy( ... )` | Zero-copy variant: you keep the buffer valid until a completion callback fires. Useful for a long, immutable pre-rendered buffer; unnecessary for small generated blocks. |
| `SDL_PutAudioStreamPlanarData( ... )` | Put per-channel (non-interleaved) buffers. |
| `SDL_GetAudioStreamQueued( stream )` | Bytes you have put that have **not yet been consumed** (counted in the *input* format; clamped to `INT_MAX`; `-1` on error). This is the latency gauge for the "push" model (chapter 8). It excludes what the device already holds in its own buffer. |
| `SDL_GetAudioStreamAvailable( stream )` | Bytes of *converted* output ready to read now. Can be lower than expected because a resampler holds data back until it has enough. Not useful for a bound playback stream, where the device does the reading. |
| `SDL_GetAudioStreamData( stream, buf, len )` | Read converted output (for unbound streams: a bound playback stream is consumed by the device). |
| `SDL_FlushAudioStream( stream )` | Declare "no more input for now": everything buffered, including data a resampler was holding back, becomes available. Use it at the **end of a finite sound**, so its last frames are not stuck. Adding data afterwards is legal but may leave an audible gap, so do not flush a continuously fed stream. |
| `SDL_ClearAudioStream( stream )` | Throw away all queued (not yet consumed) data. For a push-model engine this is the "stop everything now" call; sound ends when the device's own buffer, a few milliseconds, runs out. |
| `SDL_SetAudioStreamGain( stream, gain )` | Stream volume (default `1.0`), applied during conversion; a thread-safe way to fade a whole bus. Values above `1` can clip. |
| `SDL_SetAudioStreamFrequencyRatio( stream, ratio )` | Playback speed/pitch factor from `0.01` to `100`, applied at read time and changeable continuously. A cheap pitch/speed control for *pre-rendered* data. For generated sound, change the oscillator frequency instead. |
| `SDL_SetAudioStreamFormat( stream, src, dst )` | Change either spec (a `NULL` leaves that side unchanged). |
| `SDL_Get/SetAudioStream{Input,Output}ChannelMap` | Reorder channels. Rarely needed. |
| `SDL_PauseAudioStreamDevice` / `SDL_ResumeAudioStreamDevice` / `SDL_AudioStreamDevicePaused` | Pause state of the device behind a stream (3.7). |
| `SDL_GetAudioStreamProperties( stream )` | A property set for extension data. Not needed here. |

Format conversion and resampling **[Requirement of the model]**: if your spec differs from the device's, SDL converts for you inside the pull, on the audio thread, and the cost counts against your callback deadline (3.6). Converting is cheap but it is avoidable work; the only way to avoid it is to generate at the device's own format, which you can query with `SDL_GetAudioDeviceFormat( SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, ... )` before opening. **[Design choice]** This guide fixes 48 kHz float stereo and lets SDL convert if the hardware disagrees: it keeps the synthesis code and every tuned constant independent of the device, at the price of a conversion on 44.1 kHz hardware.

#### What it depends on
- For the simplified path: the audio subsystem and a working device; the stream owns the device it opened.
- For the explicit path: an *open logical device* to bind to, which must remain open while the stream is bound.
- Its **callback and callback userdata** (if any) must stay valid for the stream's whole life.
- Data you `Put` must match the stream's current input spec.

#### How it's debugged
- `SDL_GetAudioStreamFormat( stream, &src, &dst )` and log both: it shows whether SDL is converting.
- `SDL_GetAudioStreamQueued( stream )` over time: in a pull/callback design it should hover near a small constant; in a push design it is your latency, and when it reaches zero you are underrunning (the device is playing silence, heard as crackle).
- Silence with no error: the device is still paused (forgot `SDL_ResumeAudioStreamDevice` after `SDL_OpenAudioDeviceStream`), or the stream is unbound, or its gain is `0`, or the logical device's gain is `0`.
- Garbled or wrong-speed sound: see the format list in 3.4.
- Not calling `SDL_FlushAudioStream` after a *finite* sound that is resampled: the final few milliseconds never play.

#### How it's cleaned up
`SDL_DestroyAudioStream( stream )`: unbinds it if bound, frees everything including queued audio (no need to clear first), and, for a stream from `SDL_OpenAudioDeviceStream`, **also closes the device**. SDL's source takes the device lock to unbind, so it waits for an in-flight callback to finish; once it returns your callback will not run again. **Never call it from inside the stream's own callback** (the header forbids it). Destroy streams before the objects their callbacks use, and before quitting the subsystem. (See `StreamDeleter` in 3.3.)

### 3.6 The stream callback

#### What it is
```text
typedef void ( SDLCALL * SDL_AudioStreamCallback )( void * userdata, SDL_AudioStream * stream,
                                                     int additional_amount, int total_amount );
```
A function SDL calls when data passes through a stream. For synthesis you want the **get callback** (`SDL_SetAudioStreamGetCallback`, or the `callback` argument of `SDL_OpenAudioDeviceStream`): it fires just *before* the consumer reads from the stream, giving you the chance to `Put` more data on demand. (There is also a *put* callback, `SDL_SetAudioStreamPutCallback`, fired when data is added; it is not used here.) This is the closest thing to SDL2's audio callback, and the right shape for procedural audio: SDL asks, you generate what is needed at the moment it is needed, so there is no queue to size.

**What the arguments mean** (header, and the SDL source that invokes it):
- `additional_amount`: **bytes** of data, in the stream's *input* format (ours: `F32` stereo), still needed to satisfy the current request *after* counting what is already queued in the stream. It may be `0` (the stream already holds enough), may vary from call to call, and may slightly overestimate (because of buffering or resampling).
- `total_amount`: the **total** bytes (again in the input format) the consumer is requesting right now, ignoring what is queued. For a get callback the two differ by whatever is already queued.
- You are *not* obliged to supply exactly that much: you may supply more, less or none. The consumer takes what exists; the rest of the device buffer is filled with silence. More than needed is not lost: it stays queued.

**What thread it runs on.** An SDL-owned **audio thread** (one per physical device), not your main thread. The header says only that callbacks "may run from any thread"; SDL's source shows the device thread loop (`SDL_PlaybackAudioThreadIterate`) holding the device lock while it pulls from your stream, so while your callback runs SDL holds **two locks, the device's and the stream's**. (On Emscripten without threads there is no audio thread; see chapter 9.)

**Real-time constraints [Requirement].** The callback has until the device buffer drains (21 ms at 1024 frames and 48 kHz) to produce its output, *including* SDL's conversion afterwards, and it blocks the device while it runs. Therefore, inside it, do not:
- allocate or free memory (`new`, `std::vector` growth, `std::string`, `std::function` that allocates, `std::shared_ptr` copies that hit the allocator): the allocator may take a lock held by a thread that was preempted;
- take a lock another thread may hold for long (a `std::mutex` shared with the game thread), or wait on anything (I/O, a condition variable, `Sleep`);
- do file or network I/O, or log (`SDL_Log` locks and writes);
- throw (Skye must also build with exceptions disabled, and an exception escaping a C callback is undefined behaviour anyway);
- call SDL audio functions that take the device lock (see 3.8);
- call `SDL_DestroyAudioStream` on the stream.

Allowed: arithmetic, reading and writing memory you preallocated, atomics, lock-free queues, and `SDL_PutAudioStreamData` on the same stream (that is its purpose).

#### How it's created / acquired
You write a free function or static member with the `SDLCALL` calling convention and register it:
- `SDL_OpenAudioDeviceStream( devid, &spec, callback, userdata )`, or
- `SDL_SetAudioStreamGetCallback( stream, callback, userdata )` (returns `false` only if `stream` is `NULL`; takes the stream's lock, so a callback in flight finishes first; pass `NULL` to remove it).

`userdata` is an opaque pointer back to your object; the object must outlive the stream and must not move.

Below: the renderer interface used by the rest of the guide, and an output object that adapts SDL's byte-counting callback to it. The callback turns `additional_amount` into a frame count, renders that many frames in chunks that fit a preallocated scratch buffer, and puts each chunk.

```cpp
namespace skye::audio {

// Something that can synthesise audio. Render() runs on the audio thread.
class AudioRenderer {
public:
  virtual ~AudioRenderer() = default;

  // Fills `out` (a whole number of interleaved stereo frames) with samples. Must not block, allocate or throw.
  virtual void Render( std::span<float> out ) noexcept = 0;
};

inline constexpr int MAX_RENDER_FRAMES = 512; // Scratch size; also bounds one Render() call.

// Opens the default playback device with one stream and pulls audio from an AudioRenderer.
class AudioOutput {
private:
  AudioSubsystem                                  subsystem_; // Declared first: destroyed last.
  AudioRenderer &                                 renderer_;
  std::array<float, MAX_RENDER_FRAMES * CHANNELS> scratch_{};
  StreamPtr                                       stream_;    // Declared last: destroyed first.

  static void SDLCALL Callback( void * userdata, SDL_AudioStream * stream, int additional, int /*total*/ ) {
    auto & self       = *static_cast<AudioOutput *>( userdata );
    int    framesLeft = additional / FRAME_BYTES; // Whole frames only.

    while ( framesLeft > 0 ) {
      const int  frames = std::min( framesLeft, MAX_RENDER_FRAMES );
      const auto block  = std::span<float>{ self.scratch_.data(), static_cast<size_t>( frames * CHANNELS ) };

      self.renderer_.Render( block );
      // Can only fail on allocation failure inside SDL. There is nothing safe to do about it here.
      SDL_PutAudioStreamData( stream, block.data(), frames * FRAME_BYTES );
      framesLeft -= frames;
    }
  }

public:
  explicit AudioOutput( AudioRenderer & renderer )
    : renderer_{ renderer } {
    // The device starts paused, so no callback can fire before Start().
    stream_.reset( SDL_OpenAudioDeviceStream( SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &OUTPUT_SPEC,
                                              &AudioOutput::Callback, this ) );
    if ( !stream_ ) Fail( "SDL_OpenAudioDeviceStream" );
  }

  AudioOutput( const AudioOutput & )             = delete; // SDL holds `this`.
  AudioOutput & operator=( const AudioOutput & ) = delete;

  // Starts the callbacks. Call once everything the renderer needs is ready.
  void Start() {
    if ( !SDL_ResumeAudioStreamDevice( stream_.get() ) ) Fail( "SDL_ResumeAudioStreamDevice" );
  }

  [[nodiscard]] SDL_AudioStream * Stream() const noexcept { return stream_.get(); }
};

}
```

Two details worth understanding:
- **Why `additional` and not `total`.** If you generate `total` frames on each call while the stream already holds some, you over-produce every time and the queue (and so the latency) grows without bound. Generating `additional` keeps the queue at a steady, small depth: SDL has already subtracted what it holds.
- **Chunking.** In SDL's source the device asks for one whole device buffer per pull (1024 frames in the default configuration), more than a small scratch buffer. Rendering in chunks of at most 512 frames bounds the scratch memory and gives per-chunk work, such as the command processing in chapter 8, a fixed granularity. Producing slightly more than asked is harmless: it stays queued and is subtracted from the next `additional`.

#### How it's used
`Start()` resumes the device, and from then on SDL calls the callback repeatedly, about once per device buffer, until the device is paused (3.7) or the stream is destroyed. Your game thread never calls it. It communicates with the game thread through the mechanisms of chapter 8.

#### What it depends on
- The stream (3.5) and, through it, the device being open and not paused.
- `userdata` and everything the renderer touches must stay alive and valid. In the sketch, `renderer_` is a reference, so the *renderer must outlive the `AudioOutput`*.
- Anything shared with the game thread must be thread-safe (chapter 8).

#### How it's debugged
- Do not sit in a breakpoint inside it for long: while stopped, the device starves. Prefer counters/atomics you read from the game thread (callback count, max duration; 10.4).
- Log from the *game* thread by reading atomics, not with `SDL_Log` in the callback.
- If the callback is "not called": the device is paused, never resumed, or the stream was created without a callback and you are expected to `Put` yourself.
- `additional_amount == 0` is often normal (the queue is already full); it is a bug only if you needed to produce data and did not.
- Underruns: the callback took longer than the buffer period, or it did not produce enough. Time it (10.4) and compare to the budget.
- Hangs on shutdown: something in the callback is blocked on a lock the shutting-down thread holds (destroying the stream waits for the callback).

#### How it's cleaned up
It is registered with the stream and goes away with it: destroy the stream (`StreamPtr` reset), and only then destroy `userdata` and the renderer. To unregister without destroying: `SDL_SetAudioStreamGetCallback( stream, nullptr, nullptr )`, which waits for a running callback to return.

### 3.7 Pausing and resuming

#### What it is
Device-level **pause state**. A paused *logical* device keeps its streams bound, but SDL stops pulling from them: callbacks stop, nothing is mixed, the hardware gets silence. It is the right tool for a pause menu, a minimised window, or a loading screen.

#### How it's created / acquired
It is a property of every logical device. Initial state: **unpaused** for devices from `SDL_OpenAudioDevice`; **paused** for the device behind an `SDL_OpenAudioDeviceStream` stream.

#### How it's used
| Call | Notes |
|---|---|
| `SDL_PauseAudioDevice( devid )` / `SDL_ResumeAudioDevice( devid )` | For logical devices from `SDL_OpenAudioDevice`. Idempotent. Physical devices cannot be paused. |
| `SDL_AudioDevicePaused( devid )` | Query. |
| `SDL_PauseAudioStreamDevice( stream )` / `SDL_ResumeAudioStreamDevice( stream )` / `SDL_AudioStreamDevicePaused( stream )` | The same through a stream, for the simplified path. |

When paused the callback is not called, so **voices do not advance**: envelopes and delay tails freeze and resume exactly where they were. Whether that is wanted is a design choice: a pause menu usually wants UI sounds to keep working, which needs a second logical device, or pausing the game's sounds by command (stopping or ducking voices) instead of pausing the device.

Pausing is a hard cut. If clicks matter, fade the master gain to zero over about 10 ms (4.9, 4.10) and pause when the fade completes.

#### What it depends on
An open logical device. All calls are thread-safe.

#### How it's debugged
"No sound at all and no error": check `SDL_AudioStreamDevicePaused` first. Forgetting `SDL_ResumeAudioStreamDevice` after `SDL_OpenAudioDeviceStream` is the most common SDL3 audio mistake.

#### How it's cleaned up
Nothing: it is state. Closing a paused device is fine.

### 3.8 `SDL_LockAudioStream`

#### What it is
Each stream has an internal mutex protecting its data structures. `SDL_LockAudioStream( stream )` / `SDL_UnlockAudioStream( stream )` let *you* take that mutex. It is **recursive** (the same thread can lock it repeatedly). SDL holds this same mutex while it runs the stream's callbacks, so while you hold it **the callback is guaranteed not to be running**. That makes it a ready-made way to protect small pieces of shared data between your thread and the callback, without creating a mutex of your own.

#### How it's created / acquired
It exists with the stream. `SDL_LockAudioStream` returns `false` on failure (a `NULL` stream). Unlock must be called from the same thread that locked.

#### How it's used
Wrap it in a guard and keep the critical section **tiny**: while you hold it, the audio thread waits when it next needs this stream, and a long hold is an underrun.

```cpp
namespace skye::audio {

// RAII guard for SDL_LockAudioStream.
class StreamLock {
private:
  SDL_AudioStream * stream_;

public:
  explicit StreamLock( SDL_AudioStream * stream )
    : stream_{ stream } {
    SDL_LockAudioStream( stream_ );
  }
  ~StreamLock() { SDL_UnlockAudioStream( stream_ ); }

  StreamLock( const StreamLock & )             = delete;
  StreamLock & operator=( const StreamLock & ) = delete;
};

}
```

Lock-ordering warning from the header: when the callback runs, SDL holds the **device** mutex and then the **stream** mutex. If you hold the stream lock and then call an SDL function that wants the device mutex, while the audio thread holds the device mutex and wants your stream mutex, you deadlock. So while holding the stream lock: touch only your own data; do not call device-level SDL calls (open, close, pause, bind, `SDL_SetAudioPostmixCallback`, ...).

Trade-offs against a lock-free queue are in chapter 8.

#### What it depends on
The stream.

#### How it's debugged
Symptoms of misuse: audio hitches when the game does heavy work *while holding the lock*; a deadlock at shutdown or device change if the lock is held across an SDL device call. Instrument hold times.

#### How it's cleaned up
Unlock exactly once per lock (RAII). Never destroy the stream while holding its lock.

### 3.9 Device events

#### What it is
Events telling the *main thread* that the set of audio devices changed:
- `SDL_EVENT_AUDIO_DEVICE_ADDED`: a device appeared. SDL sends one per device it finds at initialisation, then only for hot-plugs.
- `SDL_EVENT_AUDIO_DEVICE_REMOVED`: a device disappeared. If you opened a *specific* device, your logical device becomes a silent zombie and you should react (switch device or tell the user). A device opened as the *default* is migrated by SDL instead (the physical device's own `REMOVED` event is still sent).
- `SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED`: the system changed a device's format (for example the sample rate in the OS sound settings, or a migration to different hardware). SDL keeps converting from your stream's format to the new device format, so a program that generates at a fixed rate needn't do anything. A program that generates at the *device's* rate must re-query the format and reconfigure its oscillators.

The payload is `event.adevice` (`SDL_AudioDeviceEvent`): `type`, `which` (the device ID; may be a physical or a logical ID), `recording` (`false` for playback), and a `timestamp` in nanoseconds (`SDL_GetTicksNS()` base). SDL's source queues these on an internal list and pushes them when the event queue is pumped, i.e. **on the thread that calls `SDL_PollEvent` / `SDL_PumpEvents`**, "away from any of our internal threads". They arrive with the rest of SDL's events, so Skye's platform event loop sees them.

#### How it's created / acquired
Automatically, once the audio subsystem is initialised and events are pumped. No registration.

#### How it's used
```cpp
namespace skye::audio {

// Call for every SDL_Event the platform layer pumps.
void HandleAudioDeviceEvent( const SDL_Event & event ) {
  switch ( event.type ) {
  case SDL_EVENT_AUDIO_DEVICE_ADDED:
  case SDL_EVENT_AUDIO_DEVICE_REMOVED:
  case SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED: {
    const SDL_AudioDeviceEvent & e = event.adevice;
    if ( e.recording ) break; // Playback only.

    const char * name = SDL_GetAudioDeviceName( e.which ); // May be NULL once the device is gone.
    SDL_Log( "audio device event %u: id %u '%s'", static_cast<unsigned>( e.type ),
             static_cast<unsigned>( e.which ), name ? name : "?" );
    // Policy lives here: refresh a device list in the options menu; for FORMAT_CHANGED, re-query
    // SDL_GetAudioStreamFormat if anything depends on the device rate; for REMOVED of a specific
    // device, reopen the default.
    break;
  }
  default:
    break;
  }
}

}
```

#### What it depends on
An initialised audio subsystem and a pumped event queue.

#### How it's debugged
Log them. If no events ever arrive, nothing pumps the queue. The initial `ADDED` burst is normal. Unplug headphones while the game runs as a manual test; with the default device, audio should continue on the speakers.

#### How it's cleaned up
Nothing to release. The device IDs inside stale events may no longer be valid.

### 3.10 The postmix callback

#### What it is
```text
typedef void ( SDLCALL * SDL_AudioPostmixCallback )( void * userdata, const SDL_AudioSpec * spec,
                                                      float * buffer, int buflen );
bool SDL_SetAudioPostmixCallback( SDL_AudioDeviceID devid, SDL_AudioPostmixCallback callback, void * userdata );
```
A hook on a *logical device* that sees (and may modify) the **final mix**, after all streams have been converted and mixed and the stream and device gains applied, right before the data goes to the hardware. The data is always `float` (`SDL_AUDIO_F32`); `spec` gives the channel count and rate (which can change between calls if the device changes); `buflen` is in **bytes**. It runs on the audio thread, so everything in 3.6 applies, and it delays submission to the device, so it must be quick.

Use it for things that must see the *final* signal: a level meter, an oscilloscope or spectrum visualiser, or capturing the output to a WAV for tests. It is *not* the place for synthesis (you would be generating in the device's format, which can change) and not a replacement for a limiter inside your own mixer (5.4).

#### How it's created / acquired
`SDL_SetAudioPostmixCallback( devid, callback, userdata )`; `NULL` disables it. It returns `false` on error. It blocks until the device is between iterations, so an existing callback finishes first. `devid` is a logical device: for the simplified path use `SDL_GetAudioStreamDevice( stream )`.

```cpp
namespace skye::audio {

// Peak level of the most recent mix block, readable from any thread.
struct PeakMeter {
  std::atomic<float> peak{ 0.0f };
};

inline void SDLCALL PostmixPeak( void * userdata, const SDL_AudioSpec *, float * buffer, int buflen ) {
  auto &    meter = *static_cast<PeakMeter *>( userdata );
  const int count = buflen / static_cast<int>( sizeof( float ) );

  auto peak = 0.0f;
  for ( int i = 0; i < count; ++i )
    peak = std::max( peak, std::fabs( buffer[i] ) );
  meter.peak.store( peak, std::memory_order_relaxed );
}

// Installs the meter on the device behind `stream`. `meter` must outlive the stream.
inline bool InstallPeakMeter( SDL_AudioStream * stream, PeakMeter & meter ) {
  return SDL_SetAudioPostmixCallback( SDL_GetAudioStreamDevice( stream ), &PostmixPeak, &meter );
}

}
```

#### How it's used
Read `meter.peak` from the game thread (a debug overlay) to see output level and detect clipping (`>= 1.0`).

#### What it depends on
An open logical device; `userdata` valid until the callback is removed or the device closed.

#### How it's debugged
Use it *as* a debugging tool. If the meter shows `> 1.0` the mix clips; if it shows exactly `0` while you expect sound, the problem is upstream of the device.

#### How it's cleaned up
Set it to `NULL` before the userdata dies, or close the device first.

### 3.11 Loading WAV files

#### What it is
`SDL_LoadWAV` (and `SDL_LoadWAV_IO` for any `SDL_IOStream`, such as a memory or packaged-asset stream) decodes a RIFF/WAVE file into memory. It is included here for comparison: it is the *recorded-sound* path to the same destination as a synthesised one. Supported (from the header): PCM 8/16/24/32-bit, 32-bit float, Microsoft and IMA ADPCM, A-law and mu-law.

Procedural versus recorded, in engineering terms:
- *Memory:* a procedural sound is a few dozen bytes of parameters; a recorded half-second effect at 48 kHz stereo float is 192 KB.
- *CPU:* a procedural sound costs CPU in the callback every time it plays; a recorded sound costs a memory read.
- *Variation:* procedural sound can be randomised and parameterised at run time for free (pitch up with speed, a different explosion each time); recorded sound needs variants.
- *Realism:* recordings win for complex natural sounds; procedural wins for synthetic and chiptune-style sounds and for anything that must react continuously to game state (engine hum, charge-up).
- *Path:* both end as float frames put into a stream, so a mixer can play both through the same voice mechanism.

#### How it's created / acquired
```text
bool SDL_LoadWAV( const char * path, SDL_AudioSpec * spec, Uint8 ** audio_buf, Uint32 * audio_len );
```
Returns `true` on success, filling `spec` (the file's actual format), allocating `audio_buf` (free it with `SDL_free`) and setting `audio_len` in bytes. Returns `false` for an unreadable, corrupt or unsupported file (`SDL_GetError()`). As far as the source shows it needs only the `SDL_IOStream` and `SDL_AudioStream` machinery, not an open device, so assets can be decoded at load time away from the audio path. Here it is converted to `float` with `SDL_ConvertAudioSamples`, which allocates its output the same way:

```cpp
namespace skye::audio {

struct LoadedSound {
  std::vector<float> samples; // Interleaved.
  int                channels{ 0 };
  int                sampleRate{ 0 };
};

// Decodes a WAV file to float samples at its own rate and channel count. Returns false on failure.
// Call at load time, never from the audio thread.
inline bool LoadWavAsFloat( const char * path, LoadedSound & out ) {
  auto    spec   = SDL_AudioSpec{};
  Uint8 * raw    = nullptr;
  Uint32  rawLen = 0;
  if ( !SDL_LoadWAV( path, &spec, &raw, &rawLen ) ) return false;
  const auto rawOwner = std::unique_ptr<Uint8, SDLFree>{ raw };

  const auto dst       = SDL_AudioSpec{ SDL_AUDIO_F32, spec.channels, spec.freq };
  Uint8 *    converted = nullptr;
  auto       convLen   = 0;
  if ( !SDL_ConvertAudioSamples( &spec, raw, static_cast<int>( rawLen ), &dst, &converted, &convLen ) )
    return false;
  const auto convOwner = std::unique_ptr<Uint8, SDLFree>{ converted };

  out.channels   = spec.channels;
  out.sampleRate = spec.freq;
  out.samples.resize( static_cast<size_t>( convLen ) / sizeof( float ) );
  std::memcpy( out.samples.data(), converted, out.samples.size() * sizeof( float ) );
  return true;
}

}
```

#### How it's used
Keep the `LoadedSound` in your asset table. A voice reads it with a fractional read position and linear interpolation (the same idea as `DelayLine::ReadFractional` in chapter 6) to play it at any pitch. To feed it unprocessed to a stream: `SDL_PutAudioStreamData( stream, samples.data(), samples.size() * sizeof( float ) )` into a stream whose input spec matches the sound, then `SDL_FlushAudioStream` after the last piece.

#### What it depends on
A readable file or IO stream. Not the device.

#### How it's debugged
Log `spec` after loading: the format, channel count and rate. A wrong playback speed means the *file's* rate (say 44.1 kHz) was assumed to be the engine's; a sound twice as fast, or in one ear only, means the channel count was assumed.

#### How it's cleaned up
`SDL_free( audio_buf )` (done by `SDLFree` above).

### 3.12 Putting it together: a renderer and an output

A complete, minimal use of 3.1-3.6: a renderer that plays a 440 Hz sine, driven by `AudioOutput`. The oscillator here is deliberately naive; chapter 4 replaces it.

```cpp
namespace skye::audio {

// A constant 440 Hz tone at -12 dBFS. Runs on the audio thread.
class SineRenderer final : public AudioRenderer {
private:
  double phase_{ 0.0 };                     // Cycles, in [0, 1).
  double increment_{ 440.0 / SAMPLE_RATE }; // Cycles per sample frame.
  float  amplitude_{ 0.25f };

public:
  void Render( std::span<float> out ) noexcept override {
    for ( size_t i = 0; i + 1 < out.size(); i += CHANNELS ) {
      const auto sample = amplitude_ * static_cast<float>( std::sin( 2.0 * std::numbers::pi * phase_ ) );
      out[i]            = sample; // Left
      out[i + 1]        = sample; // Right
      phase_ += increment_;
      if ( phase_ >= 1.0 ) phase_ -= 1.0;
    }
  }
};

// Plays the tone for the given number of milliseconds, then shuts down in the right order.
inline void PlayTestTone( int milliseconds ) {
  SineRenderer renderer;
  AudioOutput  output{ renderer }; // Subsystem, device, stream, bind. Paused.
  LogAudioDrivers();
  output.Start();                  // Callbacks begin here.
  SDL_Delay( static_cast<Uint32>( milliseconds ) );
}                                  // `output` (stream, device, subsystem) is destroyed before `renderer`.

}
```

Destruction order here is: `output` first (it was constructed second), which stops the callbacks and closes the device, then `renderer`. That is the general rule for everything in this guide: **stop the thing that calls you before destroying what it calls.**

---

## 4. DSP building blocks

Everything in this chapter is plain C++ with no SDL dependency. That is deliberate: DSP code that does not touch SDL can be tested offline (chapter 10), run on any thread, and reused unchanged on a future Emscripten build.

All of it is written **per sample**: `Next()` or `Process( x )` produces or transforms one number. This is the simplest correct form. Production code often processes blocks (arrays) at a time for speed, but the maths is the same.

### 4.1 Phase accumulators

An oscillator is a function of **phase**: the position within one cycle. Write the phase as a number `phi` in `[0, 1)` (cycles, not radians; convert with `2 * pi * phi` when a trig function wants it). A tone of frequency `f` advances the phase by `f / fs` cycles per sample frame. That quantity is the **phase increment** `dt = f / fs`; it is also the fraction of a cycle one sample represents, and it is the key number for anti-aliasing (4.3).

```text
phi[n+1] = phi[n] + f / fs        (then subtract 1 when phi >= 1)
```

Why accumulate instead of computing `sin( 2 * pi * f * n / fs )` directly? Because `f` changes. With `sin( 2 * pi * f * t )` and a changing `f`, the phase `f * t` jumps (it is the product of two moving things), producing a click. Accumulating the increments makes the phase continuous *whatever* `f` does: a frequency sweep or vibrato changes only the slope of the phase, never its value.

**Precision [Requirement].** Keep the phase in a `double`. A `float` has 24 bits of mantissa: near `1.0` its resolution is about `6e-8` cycles, comparable to the increment of a slow LFO (0.1 Hz at 48 kHz is `2e-6` cycles per sample), so a `float` phase accumulates a visible frequency error and drifts. A `double` has 53 bits and is effectively exact. Convert to `float` only when computing the waveform value.

```cpp
namespace skye::audio {

// A phase in cycles, in [0, 1). Advance() returns the phase *before* stepping.
class Phasor {
private:
  double phase_{ 0.0 };
  bool   wrapped_{ false };

public:
  void Reset( double phase = 0.0 ) noexcept {
    phase_   = phase;
    wrapped_ = false;
  }
  [[nodiscard]] double Phase() const noexcept { return phase_; }

  // True if the last Advance() crossed a cycle boundary (the "sync" or "wrap" event).
  [[nodiscard]] bool Wrapped() const noexcept { return wrapped_; }

  // Steps by `increment` cycles (frequency / SAMPLE_RATE; may be negative for through-zero FM).
  double Advance( double increment ) noexcept {
    const double current = phase_;
    phase_ += increment;
    wrapped_ = phase_ >= 1.0 || phase_ < 0.0;
    if ( wrapped_ ) phase_ -= std::floor( phase_ );
    return current;
  }
};

}
```

### 4.2 Oscillators and aliasing

The basic periodic waveforms, as functions of phase `t` in `[0, 1)`:

| Waveform | Formula | Harmonics (relative amplitude) | Sound |
|---|---|---|---|
| Sine | `sin( 2 * pi * t )` | fundamental only | pure, soft, "flute-like" |
| Sawtooth | `2 * t - 1` | all, `1 / h` | bright, buzzy, "brass/strings" |
| Square | `t < 0.5 ? 1 : -1` | odd only, `1 / h` | hollow, "clarinet", classic chiptune |
| Pulse (width `w`) | `t < w ? 1 : -1` | all except multiples of `1/w`, roughly `sin( pi h w ) / h` | thin and nasal as `w` shrinks |
| Triangle | `1 - 4 * abs( t - 0.5 )` | odd only, `1 / h^2` | soft, between sine and square |

(`h` is the harmonic number: the component at `h * f`.) The harmonic series is why the shapes sound as they do: a saw's `1/h` rolloff is slow, so it is full of high harmonics; a triangle's `1/h^2` rolloff makes it mellow.

**Aliasing, with numbers.** These harmonic series are infinite. Sampling folds every component above Nyquist back into the audible range (chapter 2). Take a 5 kHz sawtooth at `fs = 48 kHz`. Its harmonics sit at 5, 10, 15, 20 kHz (all fine), then 25 kHz, which folds to `48 - 25 = 23` kHz, then 30 kHz which folds to 18 kHz, 35 kHz to 13 kHz, 40 kHz to 8 kHz, 45 kHz to 3 kHz, 50 kHz to 2 kHz, and so on. The folded partials at 23, 18, 13, 8, 3, 2 kHz are **not** multiples of 5 kHz: they are inharmonic, and because the saw's rolloff is only `1/h` they are loud (the 25 kHz harmonic is at 20 % of the fundamental, about -14 dB). You hear them as a metallic, "digital" whine, and they *move the wrong way* when you sweep the pitch upward. Aliasing is the signature flaw of naive synthesis.

Which waveforms suffer? A **sine** has no harmonics, so it never aliases. A **triangle** aliases only slightly (`1/h^2`). **Saw and square** alias badly because they have *discontinuities* (jumps), and a jump contains infinitely many harmonics decaying only as `1/h`. Fixes, in increasing cost: generate them band-limited (4.3), restrict the pitch range, or oversample (generate at `4 * fs`, low-pass, decimate: the most general fix, also needed for non-linear effects such as distortion, at four times the CPU cost).

The naive versions, for reference and for the aliasing experiment in chapter 10:

```cpp
namespace skye::audio {

enum class Waveform : uint8_t { Sine, Saw, Square, Triangle };

// Naive (aliasing) waveforms of phase t in [0, 1). Reference only; see Oscillator below.
[[nodiscard]] inline float NaiveWave( Waveform waveform, float t, float pulseWidth = 0.5f ) noexcept {
  switch ( waveform ) {
  case Waveform::Sine:     return std::sin( TAU * t );
  case Waveform::Saw:      return 2.0f * t - 1.0f;
  case Waveform::Square:   return t < pulseWidth ? 1.0f : -1.0f;
  case Waveform::Triangle: return 1.0f - 4.0f * std::fabs( t - 0.5f );
  }
  return 0.0f;
}

}
```

### 4.3 Band-limited oscillators: PolyBLEP, wavetables, BLIT

**PolyBLEP** (polynomial band-limited step) is the cheapest effective fix and works per sample with no tables. The idea: an ideal discontinuity, once band-limited, is not a vertical jump but a smooth S-shaped transition lasting a couple of samples. Take the naive waveform and, only in the samples immediately before and after each jump, add a small *correction* that replaces the vertical edge with a two-sample polynomial approximation of that S-curve. Far from a jump the correction is zero, so the cost is one compare per sample.

The correction function takes the phase `t` and the phase increment `dt` (the fraction of a cycle one sample lasts, which sets how wide "two samples" is):

```text
t in [0, dt):        x = t / dt;          residual = 2x - x^2 - 1          (just after the jump)
t in (1 - dt, 1):    x = ( t - 1 ) / dt;  residual = x^2 + 2x + 1          (just before the jump)
otherwise:           0
```
A saw `2t - 1` falls by 2 at the wrap, so `saw = ( 2t - 1 ) - residual( t )`: at the wrap `residual` is `-1` just after and `+1` just before, which turns the vertical drop into a smooth passage through zero. A rising edge of a square wave *adds* the residual; a falling edge at `t = w` *subtracts* the residual evaluated at the phase measured from that edge. For narrow pulses clamp `w` to at least `2 * dt` so that the two corrections never overlap.

A **triangle** has no jumps but has slope discontinuities (corners), which alias much less. The standard way to get a clean one is to integrate a PolyBLEP square: the integral of a square wave is a triangle. In discrete time the integral is a running sum; it must be *leaky*, or tiny rounding errors accumulate into a drifting DC offset. The leak (`0.9999` per sample) is a high-pass at about 0.8 Hz, so very low triangle pitches lose a little amplitude. The `4 * dt` scale makes the output swing exactly `-1..1`: the integrand is `+-1`, a half-cycle lasts `1 / ( 2 dt )` samples, and the area under it is `2`.

```cpp
namespace skye::audio {

// Polynomial band-limited step residual. t in [0, 1), dt = frequency / SAMPLE_RATE.
[[nodiscard]] inline float PolyBlep( float t, float dt ) noexcept {
  if ( t < dt ) {
    t /= dt;
    return t + t - t * t - 1.0f;
  }
  if ( t > 1.0f - dt ) {
    t = ( t - 1.0f ) / dt;
    return t * t + t + t + 1.0f;
  }
  return 0.0f;
}

// A square/pulse wave with PolyBLEP-corrected edges at t = 0 (rising) and t = pulseWidth (falling).
[[nodiscard]] inline float SquareBlep( float t, float dt, float pulseWidth ) noexcept {
  auto value = t < pulseWidth ? 1.0f : -1.0f;
  value += PolyBlep( t, dt );
  auto shifted = t - pulseWidth;
  if ( shifted < 0.0f ) shifted += 1.0f;
  return value - PolyBlep( shifted, dt );
}

// A band-limited oscillator (PolyBLEP). One instance per voice.
class Oscillator {
private:
  Phasor phasor_{};
  float  triangle_{ -1.0f }; // Integrator state for the triangle wave.

public:
  // Starts at `phase` (cycles). The integrator is set to the exact triangle value at that phase.
  void Reset( double phase = 0.0 ) noexcept {
    phasor_.Reset( phase );
    triangle_ = 1.0f - 4.0f * std::fabs( static_cast<float>( phase ) - 0.5f );
  }

  // True if the last Next() wrapped the phase (once per cycle).
  [[nodiscard]] bool Wrapped() const noexcept { return phasor_.Wrapped(); }

  // One sample at `frequency` Hz. `pulseWidth` applies to Square only.
  [[nodiscard]] float Next( Waveform waveform, double frequency, float pulseWidth = 0.5f ) noexcept {
    const auto increment = std::clamp( frequency / SAMPLE_RATE, 0.0, 0.45 ); // Never at or above Nyquist.
    const auto dt        = static_cast<float>( increment );
    const auto t         = static_cast<float>( phasor_.Advance( increment ) );

    switch ( waveform ) {
    case Waveform::Sine:
      return std::sin( TAU * t );
    case Waveform::Saw:
      return 2.0f * t - 1.0f - PolyBlep( t, dt );
    case Waveform::Square:
      return SquareBlep( t, dt, std::clamp( pulseWidth, 2.0f * dt, 1.0f - 2.0f * dt ) );
    case Waveform::Triangle:
      triangle_ = triangle_ * 0.9999f + 4.0f * dt * SquareBlep( t, dt, 0.5f );
      return triangle_;
    }
    return 0.0f;
  }
};

}
```

**Wavetables.** Precompute one cycle of the waveform into an array and, per sample, read it at the current phase with linear interpolation. Band-limiting is done *offline* at table-build time: a table for a given pitch range contains only the harmonics that stay below Nyquist for the highest pitch of that range. A synth keeps one table per octave (a "mipmap" of the waveform, in graphics terms) and picks by frequency. It costs memory and a table lookup per sample, but gives *arbitrary* shapes (any harmonic recipe) at fixed cost, and aliasing is limited to the interpolation error. Build tables at start-up, never on the audio thread.

```cpp
namespace skye::audio {

// Band-limited sawtooth wavetable: ten tables, one per octave starting at 20 Hz.
class SawWavetable {
public:
  static constexpr int   TABLE_SIZE  = 2048; // Power of two: wrap with a mask.
  static constexpr int   TABLE_COUNT = 10;
  static constexpr float LOWEST_HZ   = 20.0f;

private:
  std::array<std::vector<float>, TABLE_COUNT> tables_{};

public:
  explicit SawWavetable() {
    for ( int k = 0; k < TABLE_COUNT; ++k ) {
      // Table k serves fundamentals in [20 * 2^k, 20 * 2^( k + 1 )). Keep harmonics below Nyquist for the top.
      const auto highest   = LOWEST_HZ * std::exp2( static_cast<float>( k + 1 ) );
      const auto harmonics = std::max( 1, static_cast<int>( NYQUIST / highest ) );

      auto & table = tables_[k];
      table.assign( TABLE_SIZE, 0.0f );
      auto peak = 0.0f;
      for ( int i = 0; i < TABLE_SIZE; ++i ) {
        // Fourier series of 2t - 1:  -(2 / pi) * sum( sin( 2 pi h t ) / h ).  Truncating it causes Gibbs overshoot.
        auto sum = 0.0;
        for ( int h = 1; h <= harmonics; ++h )
          sum += std::sin( 2.0 * std::numbers::pi * h * i / TABLE_SIZE ) / h;
        table[i] = static_cast<float>( -sum );
        peak     = std::max( peak, std::fabs( table[i] ) );
      }
      for ( auto & value : table )
        value /= peak; // Normalise the overshoot away.
    }
  }

  // The table to use for `frequency`. Call once per note or per block, not per sample (it takes a log2).
  [[nodiscard]] int TableFor( float frequency ) const noexcept {
    const auto octave = std::floor( std::log2( std::max( frequency, LOWEST_HZ ) / LOWEST_HZ ) );
    return std::clamp( static_cast<int>( octave ), 0, TABLE_COUNT - 1 );
  }

  // Linear-interpolated read at `phase` in [0, 1).
  [[nodiscard]] float Read( int table, double phase ) const noexcept {
    const auto position = phase * TABLE_SIZE;
    const auto index    = static_cast<int>( position ) & ( TABLE_SIZE - 1 );
    const auto next     = ( index + 1 ) & ( TABLE_SIZE - 1 );
    const auto fraction = static_cast<float>( position - std::floor( position ) );
    const auto & values = tables_[table];
    return values[index] + ( values[next] - values[index] ) * fraction;
  }
};

}
```

**BLIT** (band-limited impulse train, Stilson and Smith, 1996) is the third classic technique: synthesise a band-limited train of unit impulses (a closed-form sum of harmonics), then *integrate* it once to get a band-limited square or twice for a triangle (with a leak to stop DC drift). It is the conceptual ancestor of BLEP methods; PolyBLEP is usually preferred in practice because it needs no integrator state and works with arbitrary waveforms by correcting each discontinuity.

### 4.4 Noise and PRNGs

**White noise** is a sequence of independent random samples: every frequency has equal energy per hertz (a flat spectrum, like white light). It is the raw material for percussion, explosions, wind, hiss and "snare". **Pink noise** loses 3 dB per octave (equal energy per octave; sounds natural and "even"), and **brown (red) noise** loses 6 dB per octave (a deep rumble).

**The random number generator matters.** Requirements for audio **[Requirement]**: no allocation and no locks (callable on the audio thread); **seedable and reproducible** (the same seed must give the same effect, on any machine: section 7); no audible periodicity (period well beyond a second); a flat spectrum. That rules out `rand()` (global state, not thread-safe, a range as small as 15 bits on MSVC, implementation-defined quality) and `std::uniform_real_distribution`: the standard does not specify the algorithm, so the same engine and seed give different numbers on MSVC and libstdc++, which destroys reproducibility. `std::mt19937` is deterministic but carries 2.5 KB of state per generator and is slower than needed. **PCG32** (O'Neill) is a good fit: 64 bits of state, an excellent statistical quality for the size, a few instructions per number. Xorshift32 (one `xor`-shift sequence, 4 bytes of state) is the minimal alternative; its quality is acceptable for noise but weaker, and it must never be seeded with zero. A linear congruential generator with a power-of-two modulus has weak low bits, which is audible when you take those bits.

Converting 32 random bits to a float in `[0, 1)` must keep only 24 bits (a float's mantissa), else rounding can yield exactly `1.0`: use `( bits >> 8 ) * 2^-24`.

```cpp
namespace skye::audio {

// PCG32 (O'Neill, 2014). Deterministic across platforms: pure integer arithmetic.
class Pcg32 {
private:
  uint64_t state_{ 0 };
  uint64_t increment_{ 0 };

public:
  explicit Pcg32( uint64_t seed = 0x853c49e6748fea9bULL, uint64_t stream = 0xda3e39cb94b95bdbULL ) noexcept {
    increment_ = ( stream << 1u ) | 1u; // Must be odd.
    static_cast<void>( Next() );
    state_ += seed;
    static_cast<void>( Next() );
  }

  [[nodiscard]] uint32_t Next() noexcept {
    const auto old = state_;
    state_         = old * 6364136223846793005ULL + increment_;
    const auto xorshifted = static_cast<uint32_t>( ( ( old >> 18u ) ^ old ) >> 27u );
    const auto rotation   = static_cast<int>( old >> 59u );
    return std::rotr( xorshifted, rotation );
  }

  // Uniform in [0, 1).
  [[nodiscard]] float NextUnit() noexcept { return static_cast<float>( Next() >> 8 ) * ( 1.0f / 16777216.0f ); }

  // Uniform in [-1, 1). White noise, at a power of 1/3 (RMS 0.577).
  [[nodiscard]] float NextSigned() noexcept { return NextUnit() * 2.0f - 1.0f; }

  // Uniform in [low, high).
  [[nodiscard]] float NextRange( float low, float high ) noexcept { return low + ( high - low ) * NextUnit(); }
};

}
```

**Pink noise** from white: filter white noise with a bank of one-pole low-passes whose summed response approximates `-3 dB/octave`. The version below is Paul Kellet's three-pole "economy" filter (from the musicdsp archive; its coefficients were tuned for about 44.1 kHz, so at 48 kHz the slope is very slightly off). Its raw gain is not unity, and pink noise has a high crest factor (peaks well above its RMS), so the scale constant below keeps peaks inside `[-1, 1]`. Measured with the code of chapter 10 on 65 536 samples at 48 kHz: the level fell by 20.4 dB over the seven octaves from 50 Hz to 12.8 kHz (2.9 dB per octave; individual octaves scatter by about 1 dB because the measurement is short), and with `PINK_SCALE = 0.11` the RMS was 0.20 and the peak 0.89 (white noise from the same generator: RMS 0.58, peak 1.0). The same method showed the brown generator below falling about 6 dB per octave above roughly 150 Hz, RMS 0.20, peak 0.89. Chapter 10 shows how to verify the slope and level of any noise source. The alternative, **Voss-McCartney**, sums several white-noise sources refreshed at octave-spaced rates: it is allocation-free, cheap, and rate-independent, at the price of a slightly lumpier spectrum.

**Brown noise** is white noise integrated: `y[n] = y[n-1] + a * x[n]`, made leaky so it does not wander off. The leaky form below has a gentle high-pass floor around 150 Hz at 48 kHz (flat below it, `-6 dB/octave` above it).

```cpp
namespace skye::audio {

// Pink-ish noise: -3 dB per octave. Feed it white noise in [-1, 1).
class PinkNoise {
private:
  float b0_{ 0.0f };
  float b1_{ 0.0f };
  float b2_{ 0.0f };

public:
  [[nodiscard]] float Next( float white ) noexcept {
    b0_ = 0.99765f * b0_ + white * 0.0990460f;
    b1_ = 0.96300f * b1_ + white * 0.2965164f;
    b2_ = 0.57000f * b2_ + white * 1.0526913f;
    return PINK_SCALE * ( b0_ + b1_ + b2_ + white * 0.1848f );
  }

private:
  static constexpr float PINK_SCALE = 0.11f;
};

// Brown (red) noise: -6 dB per octave above a low corner.
class BrownNoise {
private:
  float state_{ 0.0f };

public:
  [[nodiscard]] float Next( float white ) noexcept {
    state_ = ( state_ + 0.02f * white ) / 1.02f;
    return state_ * 3.5f;
  }
};

}
```

**Pitched noise.** Noise with a *pitch*: draw a new random value only when a phase accumulator wraps (sample-and-hold at frequency `f`). The result has a noisy spectrum whose character follows `f`: low `f` gives a crunchy rumble, high `f` a hiss. It is the classic "noise channel" of 8-bit consoles and the basis of the explosion preset in chapter 7.

### 4.5 Pitch, MIDI notes and frequency

Pitch perception is logarithmic: an **octave** is a frequency ratio of 2, and equal-tempered Western music divides it into 12 equal **semitones**, each a ratio of `2^(1/12) ~ 1.0595`. One semitone is 100 **cents**. The standard reference is A4 = 440 Hz = **MIDI note 69**; each note number is one semitone:

```text
f = 440 * 2^( ( note - 69 ) / 12 )          note = 69 + 12 * log2( f / 440 )
```
Middle C (note 60) is 261.63 Hz; note 81 (A5) is 880 Hz. A ratio of `r` is `12 * log2( r )` semitones.

Work in **semitones (logarithmic pitch)** whenever you modulate or slide pitch: a slide of "+12 semitones per second" is musically even, and vibrato of "+-0.3 semitones" sounds the same at every pitch. A slide in Hz (linear frequency) sounds fast at low pitches and slow at high ones. Convert to Hz once per sample with `exp2`.

```cpp
namespace skye::audio {

[[nodiscard]] inline float DbToGain( float db ) noexcept { return std::pow( 10.0f, db * 0.05f ); }
[[nodiscard]] inline float GainToDb( float gain ) noexcept { return 20.0f * std::log10( std::max( gain, 1.0e-9f ) ); }

[[nodiscard]] inline float SemitonesToRatio( float semitones ) noexcept { return std::exp2( semitones / 12.0f ); }
[[nodiscard]] inline float RatioToSemitones( float ratio ) noexcept { return 12.0f * std::log2( ratio ); }

[[nodiscard]] inline float MidiToFrequency( float note ) noexcept { return 440.0f * std::exp2( ( note - 69.0f ) / 12.0f ); }
[[nodiscard]] inline float FrequencyToMidi( float hertz ) noexcept { return 69.0f + 12.0f * std::log2( hertz / 440.0f ); }

}
```

### 4.6 Envelopes (ADSR)

Held at constant amplitude, any oscillator sounds like a test tone. An **envelope** is a slowly varying gain that shapes a sound over its lifetime. The classic is **ADSR**:

```text
level
 1 |      /\
   |     /  \_______ sustain
   |    /           \
   |   /             \ release
 0 |__/_______________\______ time
    A   D     S     (note off)  R
```
- **Attack**: time to rise from 0 to full level (note on).
- **Decay**: time to fall from full to the sustain level.
- **Sustain**: a *level* (not a time) held while the note is held.
- **Release**: time to fall to silence after the note is released.

A one-shot sound effect has no "held" phase; it just plays attack, decay and release, so section 7 uses a simpler attack/sustain/decay with fixed durations. ADSR is for notes whose length is decided by an external event (a key, or a game state).

**Linear versus exponential.** A *linear* ramp changes amplitude by a fixed step per sample. Hearing is logarithmic (a fixed step of dB per second sounds smooth), and natural decays (a struck string, a drum) are exponential: they lose a constant *fraction* each sample. A linear decay sounds as if it lingers and then stops abruptly; an exponential one sounds natural but, run to exactly zero, never arrives, so implementations aim at a target slightly beyond the destination and stop when it is crossed. A simple, robust way (from Nigel Redmon's EarLevel ADSR): each stage is a one-pole step towards a target `T` beyond the stage goal:

```text
level = base + level * coefficient          (one multiply and one add per sample)
coefficient = exp( -ln( ( 1 + r ) / r ) / N )         N = stage time in samples
base = ( target ) * ( 1 - coefficient )
```
`r` (the "target ratio") sets the curve: a small `r` (such as `1e-4`) is strongly exponential, a large `r` (such as 100) is almost linear. By construction the attack reaches full level after exactly `N` samples; a decay or release reaches silence in `N` samples *from full level* (so falling only to a sustain level, or from a lower starting level, takes proportionally less).

**Retriggering without clicks.** `NoteOn` starts the attack from the *current* level, not from zero, so a note retriggered during its release rises smoothly. Zero attack and release times are legal but click; keep each at 2 ms or more (4.10).

```cpp
namespace skye::audio {

class Adsr {
public:
  struct Params {
    float attack{ 0.005f };  // Seconds from 0 to full.
    float decay{ 0.100f };   // Seconds from full to 0 (falling to `sustain` takes proportionally less).
    float sustain{ 0.700f }; // Level, 0..1.
    float release{ 0.100f }; // Seconds from full to 0.
  };

  enum class Stage : uint8_t { Idle, Attack, Decay, Sustain, Release };

private:
  static constexpr float ATTACK_RATIO = 0.3f;    // Gently curved attack.
  static constexpr float DECAY_RATIO  = 0.0001f; // Strongly exponential decay and release.

  Stage stage_{ Stage::Idle };
  float level_{ 0.0f };
  float sustain_{ 0.7f };
  float attackCoefficient_{ 0.0f };
  float attackBase_{ 0.0f };
  float decayCoefficient_{ 0.0f };
  float decayBase_{ 0.0f };
  float releaseCoefficient_{ 0.0f };
  float releaseBase_{ 0.0f };

  [[nodiscard]] static float Coefficient( float seconds, float ratio ) noexcept {
    const auto samples = seconds * SAMPLE_RATE;
    return samples <= 0.0f ? 0.0f : std::exp( -std::log( ( 1.0f + ratio ) / ratio ) / samples );
  }

public:
  void SetParams( const Params & params ) noexcept {
    sustain_            = std::clamp( params.sustain, 0.0f, 1.0f );
    attackCoefficient_  = Coefficient( params.attack, ATTACK_RATIO );
    attackBase_         = ( 1.0f + ATTACK_RATIO ) * ( 1.0f - attackCoefficient_ );
    decayCoefficient_   = Coefficient( params.decay, DECAY_RATIO );
    decayBase_          = ( sustain_ - DECAY_RATIO ) * ( 1.0f - decayCoefficient_ );
    releaseCoefficient_ = Coefficient( params.release, DECAY_RATIO );
    releaseBase_        = -DECAY_RATIO * ( 1.0f - releaseCoefficient_ );
  }

  void NoteOn() noexcept { stage_ = Stage::Attack; }
  void NoteOff() noexcept {
    if ( stage_ != Stage::Idle ) stage_ = Stage::Release;
  }

  [[nodiscard]] bool  IsActive() const noexcept { return stage_ != Stage::Idle; }
  [[nodiscard]] Stage GetStage() const noexcept { return stage_; }

  [[nodiscard]] float Next() noexcept {
    switch ( stage_ ) {
    case Stage::Idle:
      break;
    case Stage::Attack:
      level_ = attackBase_ + level_ * attackCoefficient_;
      if ( level_ >= 1.0f ) {
        level_ = 1.0f;
        stage_ = Stage::Decay;
      }
      break;
    case Stage::Decay:
      level_ = decayBase_ + level_ * decayCoefficient_;
      if ( level_ <= sustain_ ) {
        level_ = sustain_;
        stage_ = Stage::Sustain;
      }
      break;
    case Stage::Sustain:
      level_ = sustain_;
      break;
    case Stage::Release:
      level_ = releaseBase_ + level_ * releaseCoefficient_;
      if ( level_ <= 0.0f ) {
        level_ = 0.0f;
        stage_ = Stage::Idle;
      }
      break;
    }
    return level_;
  }
};

}
```

### 4.7 Filters

A **filter** removes or emphasises parts of the spectrum. It is the other half of subtractive synthesis (start with a harmonically rich oscillator or noise, carve it with filters): sweeping a low-pass over a saw gives the classic "wow" of analogue synths, over noise it gives wind, explosions and cymbal-like decays.

Terms: a **low-pass** (LP) passes frequencies below the **cutoff** `fc` and attenuates those above; **high-pass** (HP) the reverse; **band-pass** (BP) passes a band around `fc`; **notch** removes one. The **order** sets the steepness: each order is 6 dB/octave of rolloff beyond the cutoff. **Resonance** (the quality factor `Q`) is a boost *at* the cutoff: a LP with `Q > 0.707` has a peak there, and the higher `Q`, the narrower and taller the peak (the filter "rings" at `fc` and, as `Q` grows without bound, self-oscillates and becomes a sine oscillator).

**One-pole** (6 dB/octave). The simplest filter, and the digital version of an RC circuit; used for smoothing (4.9), tone control and damping inside delay loops:

```text
y[n] = y[n-1] + a * ( x[n] - y[n-1] )         a = 1 - exp( -2 * pi * fc / fs )
```
High-pass is `x - lowpass( x )`.

```cpp
namespace skye::audio {

class OnePole {
private:
  float coefficient_{ 1.0f };
  float state_{ 0.0f };

public:
  void SetCutoff( float hertz ) noexcept { coefficient_ = 1.0f - std::exp( -TAU * hertz / SAMPLE_RATE ); }
  void Reset() noexcept { state_ = 0.0f; }

  [[nodiscard]] float Lowpass( float x ) noexcept {
    state_ += coefficient_ * ( x - state_ );
    return state_;
  }
  [[nodiscard]] float Highpass( float x ) noexcept { return x - Lowpass( x ); }
};

}
```

**Biquad** (2nd order, 12 dB/octave, with resonance). A biquad is the general two-pole, two-zero IIR filter:

```text
y[n] = b0 x[n] + b1 x[n-1] + b2 x[n-2] - a1 y[n-1] - a2 y[n-2]
```
Its behaviour is entirely in the five coefficients. Robert Bristow-Johnson's *Audio EQ Cookbook* gives closed-form recipes. With `w0 = 2 pi fc / fs`, `alpha = sin( w0 ) / ( 2 Q )` and `c = cos( w0 )` (all coefficients are then divided by `a0 = 1 + alpha`, and `a1 = -2c`, `a2 = 1 - alpha` before dividing):

| Type | `b0` | `b1` | `b2` |
|---|---|---|---|
| Low-pass | `( 1 - c ) / 2` | `1 - c` | `( 1 - c ) / 2` |
| High-pass | `( 1 + c ) / 2` | `-( 1 + c )` | `( 1 + c ) / 2` |
| Band-pass (0 dB peak) | `alpha` | `0` | `-alpha` |
| Notch | `1` | `-2c` | `1` |

`Q = 1 / sqrt( 2 ) ~ 0.707` is the Butterworth setting: the flattest passband, no peak. At the cutoff a resonant low-pass has a gain of about `Q` (so `Q = 10` is +20 dB, which is why resonant filters need gain compensation or a limiter downstream). For the band-pass the bandwidth is about `fc / Q`.

**Stability [Requirement].** A biquad is stable when both poles are inside the unit circle: `|a2| < 1` and `|a1| < 1 + a2` (after normalising by `a0`). The cookbook designs satisfy this for every `0 < fc < fs / 2` and every `Q > 0`: `a2 = ( 1 - alpha ) / ( 1 + alpha )` lies in `( -1, 1 )` for `alpha > 0`, and `|a1| = 2 |c| / ( 1 + alpha ) < 2 / ( 1 + alpha ) = 1 + a2`. So the practical dangers are not in the maths but in the inputs: `fc` too near 0 or Nyquist (the coefficients lose precision; clamp `fc` to about `10 Hz .. 0.45 fs`), `Q` near 0, and changing coefficients every sample, which can make a time-varying biquad misbehave (clicks, transients). The implementation uses the *transposed direct form II*, which has one add per state and good behaviour with changing coefficients, and keeps its state in `double` because the state of a low-frequency filter is a small difference of large numbers. If any filter ever produces `NaN` or `inf` the output stays broken forever (the state is poisoned); 5.3 shows a guard.

```cpp
namespace skye::audio {

enum class FilterType : uint8_t { Lowpass, Highpass, Bandpass, Notch };

struct BiquadCoefficients {
  double b0{ 1.0 };
  double b1{ 0.0 };
  double b2{ 0.0 };
  double a1{ 0.0 };
  double a2{ 0.0 };
};

// RBJ cookbook designs, normalised so that a0 = 1.
[[nodiscard]] inline BiquadCoefficients DesignBiquad( FilterType type, double cutoff, double q ) noexcept {
  const auto fc    = std::clamp( cutoff, 10.0, 0.45 * SAMPLE_RATE );
  const auto w0    = 2.0 * std::numbers::pi * fc / SAMPLE_RATE;
  const auto c     = std::cos( w0 );
  const auto alpha = std::sin( w0 ) / ( 2.0 * std::max( q, 0.05 ) );
  const auto a0    = 1.0 + alpha;

  auto result = BiquadCoefficients{};
  result.a1   = -2.0 * c / a0;
  result.a2   = ( 1.0 - alpha ) / a0;
  switch ( type ) {
  case FilterType::Lowpass:
    result.b0 = ( 1.0 - c ) * 0.5 / a0;
    result.b1 = ( 1.0 - c ) / a0;
    result.b2 = result.b0;
    break;
  case FilterType::Highpass:
    result.b0 = ( 1.0 + c ) * 0.5 / a0;
    result.b1 = -( 1.0 + c ) / a0;
    result.b2 = result.b0;
    break;
  case FilterType::Bandpass:
    result.b0 = alpha / a0;
    result.b1 = 0.0;
    result.b2 = -alpha / a0;
    break;
  case FilterType::Notch:
    result.b0 = 1.0 / a0;
    result.b1 = -2.0 * c / a0;
    result.b2 = result.b0;
    break;
  }
  return result;
}

// Transposed direct form II.
class Biquad {
private:
  BiquadCoefficients c_{};
  double             z1_{ 0.0 };
  double             z2_{ 0.0 };

public:
  void SetCoefficients( const BiquadCoefficients & c ) noexcept { c_ = c; }
  void Reset() noexcept { z1_ = z2_ = 0.0; }

  [[nodiscard]] float Process( float x ) noexcept {
    const double in  = x;
    const double out = c_.b0 * in + z1_;
    z1_              = c_.b1 * in - c_.a1 * out + z2_;
    z2_              = c_.b2 * in - c_.a2 * out;
    return static_cast<float>( out );
  }
};

}
```

**State-variable filter (SVF).** An SVF produces low-pass, band-pass and high-pass outputs *simultaneously* from one pair of integrators, and its cutoff and `Q` are independent, stable controls. It is the filter of choice for **modulated** cutoffs (envelope or LFO sweeps) because, unlike the biquad, it stays well-behaved when its coefficients change every sample. The version below is the topology-preserving-transform (zero-delay-feedback) SVF in the form published by Andrew Simper (Cytomic) and derived by Vadim Zavalishin; it is stable for all `g > 0`, `k > 0`. (The older Chamberlin SVF is cheaper but becomes unstable when `fc` approaches `fs / 6`.) `g = tan( pi fc / fs )` pre-warps the cutoff so the digital filter's cutoff lands exactly at `fc`; `k = 1 / Q` is the damping. The band output is unnormalised (its peak gain is `Q`); multiply by `k` for a unity-gain band-pass.

```cpp
namespace skye::audio {

struct SvfOutputs {
  float low;
  float band;
  float high;
};

class Svf {
private:
  double g_{ 0.1 };
  double k_{ 1.4142135 };
  double a1_{ 0.0 };
  double a2_{ 0.0 };
  double a3_{ 0.0 };
  double ic1_{ 0.0 };
  double ic2_{ 0.0 };

public:
  explicit Svf() noexcept { Set( 1000.0, 0.7071 ); }

  void Set( double cutoff, double q ) noexcept {
    const auto fc = std::clamp( cutoff, 10.0, 0.45 * SAMPLE_RATE );
    g_            = std::tan( std::numbers::pi * fc / SAMPLE_RATE );
    k_            = 1.0 / std::max( q, 0.05 );
    a1_           = 1.0 / ( 1.0 + g_ * ( g_ + k_ ) );
    a2_           = g_ * a1_;
    a3_           = g_ * a2_;
  }
  void Reset() noexcept { ic1_ = ic2_ = 0.0; }

  [[nodiscard]] double Damping() const noexcept { return k_; }

  [[nodiscard]] SvfOutputs Process( float x ) noexcept {
    const double v3 = x - ic2_;
    const double v1 = a1_ * ic1_ + a2_ * v3;
    const double v2 = ic2_ + a2_ * ic1_ + a3_ * v3;
    ic1_            = 2.0 * v1 - ic1_;
    ic2_            = 2.0 * v2 - ic2_;
    return { static_cast<float>( v2 ), static_cast<float>( v1 ), static_cast<float>( x - k_ * v1 - v2 ) };
  }
};

}
```

Cost note: `tan` in `Set` is the expensive part. When sweeping the cutoff, call `Set` every 16 to 32 samples, not every sample (the sound effect generator does).

### 4.8 Modulation: LFOs, FM, ring and amplitude modulation

**Modulation** means using one signal to vary a parameter of another. The modulator can be slow (an **LFO**, a low-frequency oscillator, below about 20 Hz, perceived as movement) or fast (audio rate, where it creates new *timbres*).

**LFO.** An ordinary oscillator running at 0.1 to 20 Hz, used as a control signal. Its output (`-1..1`) scales a parameter:
- **Vibrato**: modulating pitch (`f = f0 * 2^( depth * lfo / 12 )`, depth in semitones; 5 to 7 Hz and under a semitone is natural).
- **Tremolo**: modulating amplitude (`gain = 1 - depth * ( 1 - lfo ) / 2`).
- **Filter wobble**: modulating cutoff (in octaves, so equal ranges up and down).
- **Sample-and-hold**: a new random value at each cycle, for random steps.

LFOs need no band-limiting (their harmonics are far below Nyquist), but a stepped shape (square, S&H) applied to a parameter produces an audible click at each step, so smooth the target (4.9).

```cpp
namespace skye::audio {

enum class LfoShape : uint8_t { Sine, Triangle, Saw, Square, SampleAndHold };

class Lfo {
private:
  Phasor phasor_{};
  Pcg32  rng_{};
  float  held_{ 0.0f };

public:
  explicit Lfo( uint64_t seed = 1 ) noexcept
    : rng_{ seed } {}

  // One output in [-1, 1] at `rate` Hz. Not band-limited: for control signals only.
  [[nodiscard]] float Next( LfoShape shape, double rate ) noexcept {
    const auto t = static_cast<float>( phasor_.Advance( rate / SAMPLE_RATE ) );
    switch ( shape ) {
    case LfoShape::Sine:          return std::sin( TAU * t );
    case LfoShape::Triangle:      return 1.0f - 4.0f * std::fabs( t - 0.5f );
    case LfoShape::Saw:           return 2.0f * t - 1.0f;
    case LfoShape::Square:        return t < 0.5f ? 1.0f : -1.0f;
    case LfoShape::SampleAndHold:
      if ( phasor_.Wrapped() ) held_ = rng_.NextSigned();
      return held_;
    }
    return 0.0f;
  }
};

}
```

**Amplitude modulation (AM) and ring modulation (RM).** Multiply a carrier by a modulator. By the product-to-sum identity `sin( a ) sin( b ) = ( cos( a - b ) - cos( a + b ) ) / 2`, **ring modulation** (`carrier * modulator`) outputs *only* the sum and difference frequencies `fc +- fm` and *neither original*: two sines at 440 Hz and 100 Hz become 340 Hz and 540 Hz. With harmonically unrelated frequencies the result is inharmonic and metallic or bell-like (the Dalek voice is a voice ring-modulated by a 30 Hz sine). **Amplitude modulation** keeps the carrier: `( 1 + m * modulator ) * carrier` gives the carrier plus sidebands at `fc +- fm` of relative amplitude `m / 2`. At LFO rates it is tremolo; at audio rates it adds metallic sidebands. Both create new frequencies, so they can alias if `fc + fm` exceeds Nyquist.

**Frequency modulation (FM)** (Chowning, 1973). Modulate the *frequency* of a carrier by an audio-rate modulator. In practice it is implemented as **phase modulation**, which is mathematically the same family and easier to control:

```text
y[n] = sin( 2 pi fc t + I * sin( 2 pi fm t ) )
```
`fm` is the modulator frequency, `I` the **modulation index** (peak phase deviation in radians). The spectrum contains sidebands at `fc +- k * fm` for every integer `k`, with amplitudes given by the Bessel functions `J_k( I )`: `I = 0` is a pure sine and larger `I` moves energy into more and higher sidebands (a brighter sound). The significant bandwidth is about `2 * fm * ( I + 1 )` (Carson's rule). The ratio `fm / fc` decides the *character*: simple ratios (1:1, 2:1, 3:2) give harmonic sounds (when `fm = fc` the sidebands fall on harmonics of `fc`); irrational ratios give bells and clangs. Modulating `I` with an envelope gives plucks and brass: bright at the start, mellow as it decays. Aliasing happens when `fc + fm * ( I + 1 )` reaches Nyquist; keep `I` small at high pitches or lower it as pitch rises.

```cpp
namespace skye::audio {

// Two-operator phase modulation: sin( 2 pi fc t + index * sin( 2 pi fm t ) ).
class FmPair {
private:
  Phasor carrier_{};
  Phasor modulator_{};

public:
  // `ratio` = modulator frequency / carrier frequency.
  [[nodiscard]] float Next( double carrierHz, double ratio, float index ) noexcept {
    const auto m = std::sin( TAU * static_cast<float>( modulator_.Advance( carrierHz * ratio / SAMPLE_RATE ) ) );
    const auto c = static_cast<float>( carrier_.Advance( carrierHz / SAMPLE_RATE ) );
    return std::sin( TAU * c + index * m );
  }
};

[[nodiscard]] inline float RingModulate( float carrier, float modulator ) noexcept { return carrier * modulator; }

// `modulator` in [-1, 1]; depth in [0, 1] (1 = full tremolo down to silence).
[[nodiscard]] inline float AmplitudeModulate( float carrier, float modulator, float depth ) noexcept {
  return carrier * ( 1.0f - depth * 0.5f * ( 1.0f - modulator ) );
}

}
```

### 4.9 Parameter smoothing

A parameter set from the game (volume, pan, a filter cutoff) changes at frame rate: 60 times a second. If the audio engine applies each new value *instantly*, the signal has a small step 60 times a second: a gain that jumps from 0.5 to 0.6 multiplies the waveform by a step, producing a click-like discontinuity whenever the signal is non-zero. A stream of steps at 60 Hz is a 60 Hz buzz: **zipper noise**. The fix is to **smooth** the parameter: move it to its new value gradually over a few milliseconds, per sample.

The standard smoother is a one-pole low-pass on the control value (the same formula as 4.7), with time constant `tau`: it covers 63 % of the way in `tau`, 99 % in about `4.6 tau`. Gains and pans: `tau` of 5 ms or so. A cutoff or pitch should be smoothed in the *logarithmic* domain (smooth `log2( fc )`, then exponentiate), so the glide is musically even. A linear ramp over a fixed number of samples is the alternative when you need to land exactly on time.

Two practical traps: the exponential approach never quite arrives, which wastes CPU and, for a value decaying to zero, can produce **denormal** floats (tiny numbers that some CPUs process hundreds of times slower), so snap to the target when within a tiny epsilon; and a modulated value that *stays* smoothed forever needs `Next()` called every sample even if the target does not change.

```cpp
namespace skye::audio {

// One-pole parameter smoother. SetTarget() from anywhere on the audio thread; Next() once per frame.
class SmoothedValue {
private:
  float current_{ 0.0f };
  float target_{ 0.0f };
  float coefficient_{ 1.0f };

public:
  explicit SmoothedValue( float value = 0.0f, float timeConstantSeconds = 0.005f ) noexcept
    : current_{ value }
    , target_{ value } {
    SetTimeConstant( timeConstantSeconds );
  }

  void SetTimeConstant( float seconds ) noexcept {
    coefficient_ = seconds <= 0.0f ? 1.0f : 1.0f - std::exp( -1.0f / ( seconds * SAMPLE_RATE ) );
  }
  void SetTarget( float target ) noexcept { target_ = target; }
  void Snap( float value ) noexcept { current_ = target_ = value; } // For initialisation: no glide.

  [[nodiscard]] bool Settled() const noexcept { return current_ == target_; }

  [[nodiscard]] float Next() noexcept {
    current_ += coefficient_ * ( target_ - current_ );
    if ( std::fabs( target_ - current_ ) < 1.0e-6f ) current_ = target_;
    return current_;
  }
};

}
```

### 4.10 Click-free starts and stops

A **click** is a discontinuity: the waveform jumps in value from one sample to the next. A jump of height `h` has a spectrum that falls off only as `1 / f`, so it is broadband; the ear hears it as a "tick" even for small `h` (a jump of around 1 % of full scale, -40 dB, is audible in quiet passages). Where clicks come from, and the cure:

| Cause | Cure |
|---|---|
| A sound starts at a non-zero value (or at full gain) | Fade in: an attack of at least 2 to 5 ms (about 100 to 250 samples) |
| A sound stops abruptly (voice freed, stream cleared, device paused) | Fade out over 2 to 10 ms before stopping |
| Stealing a playing voice for a new note | Fast fade the old voice (a few ms) and start the new one at zero (5.1) |
| Gain, pan or cutoff stepped | Smooth the parameter (4.9) |
| Phase reset when a note restarts | Start an oscillator at phase 0, where a sine is at zero; or fade the old output out while the new starts |
| A DC offset in the signal (a mean that is not zero) is switched on or off | Remove DC with a blocker, below |
| Changing waveform or filter type mid-sound | Crossfade between the two outputs over a few ms |
| Output clipped | Do not clip; limit (5.4) |

**DC offset** is a constant added to the signal. It wastes headroom, and turning a sound containing DC on or off produces a click. Asymmetric processing (a rectifier, unbalanced pulse waves, noise integrators) creates it. A **DC blocker** is a very low high-pass filter: `y[n] = x[n] - x[n-1] + R y[n-1]`, with `R` just under 1 (`R = 1 - 2 pi fc / fs`, a cutoff `fc` of 10 to 20 Hz gives `R` of about 0.9987 to 0.9974 at 48 kHz).

```cpp
namespace skye::audio {

class DcBlocker {
private:
  float r_{ 0.9987f };
  float x1_{ 0.0f };
  float y1_{ 0.0f };

public:
  void SetCutoff( float hertz ) noexcept { r_ = 1.0f - TAU * hertz / SAMPLE_RATE; }

  [[nodiscard]] float Process( float x ) noexcept {
    const auto y = x - x1_ + r_ * y1_;
    x1_          = x;
    y1_          = y;
    return y;
  }
};

}
```

---

## 5. Voices, mixing and the output stage

### 5.1 Voices, allocation and stealing

A **voice** is one independent sound in flight: its own oscillators, envelope, filter state and parameters. A game fires many sounds, often overlapping and often more than the CPU budget (or the ear) can use, so an audio engine has a fixed pool of voices. The pool is fixed because the audio thread must not allocate: **preallocate `N` voice objects, and reuse them**.

The central policy question is **voice stealing**: what to do when a new sound arrives and all `N` voices are busy. Options:
1. **Drop the new sound.** Simple. Bad if the new sound is important (the player's own gun).
2. **Steal the best victim**: prefer, in order, a voice already in its release/decay tail (it is nearly inaudible), then the lowest-**priority** voice, then the **oldest**. Steal only if the victim's priority is not higher than the new sound's, else drop the new one.

Stealing causes a click: the old voice's output goes to zero in one sample. The cure used here is a **ghost**: copy the victim into a spare slot, mark the copy as a ghost, and fast-fade it (about 3 ms) while the original slot is reused by the new sound. Ghosts do not count against the polyphony limit, so the cost is a few spare slots.

Other practical points:
- **Handles.** The game thread asks "play sound X" and later may say "stop *that* one". A voice slot is reused, so a raw slot index would stop the wrong sound. The game thread therefore generates a **handle** (a counter, never `0`) for every play request, and the voice remembers it. A stale handle simply finds nothing.
- **Per-sound polyphony limits.** Fifty simultaneous coin sounds are one loud, comb-filtered mess. Usually a limit per sound ID (say 4) and a minimum retrigger interval are better than relying on global stealing. The mechanism: count voices with the same `soundID` before allocating; steal the oldest of them when over the limit.
- **Variation.** Randomise pitch (a few cents to a semitone) and volume slightly per play, with the seeded generator, so repeated sounds do not sound like a machine gun of the same sample.

The pool below is generic over a voice type that carries a `VoiceState` and can fast-release itself.

```cpp
namespace skye::audio {

// Bookkeeping every pooled voice carries.
struct VoiceState {
  uint32_t handle{ 0 };       // 0 = free slot. Otherwise identifies one playback instance.
  int      priority{ 0 };     // Higher = more important = harder to steal.
  uint64_t startOrder{ 0 };   // Monotonic start counter; smaller = older.
  bool     releasing{ false };// In its tail: the cheapest victim.
  bool     ghost{ false };    // A stolen voice finishing a fast fade; not counted against polyphony.
};

template <class V>
concept PoolVoice = std::is_trivially_copyable_v<V> && requires( V & voice ) {
  { voice.state } -> std::same_as<VoiceState &>;
  voice.BeginFastRelease();
};

template <PoolVoice Voice, size_t POLYPHONY, size_t GHOSTS = 4>
class VoicePool {
private:
  std::array<Voice, POLYPHONY + GHOSTS> voices_{};
  uint64_t                              startCounter_{ 0 };

  // True if `a` is a better steal victim than `b`.
  [[nodiscard]] static bool IsBetterVictim( const VoiceState & a, const VoiceState & b ) noexcept {
    if ( a.releasing != b.releasing ) return a.releasing;
    if ( a.priority != b.priority ) return a.priority < b.priority;
    return a.startOrder < b.startOrder;
  }

public:
  [[nodiscard]] std::span<Voice> Voices() noexcept { return voices_; }

  // The live voice for `handle`, or nullptr.
  [[nodiscard]] Voice * Find( uint32_t handle ) noexcept {
    for ( auto & voice : voices_ )
      if ( voice.state.handle == handle && handle != 0 ) return &voice;
    return nullptr;
  }

  // Returns a cleared voice, registered under `handle`, ready to be started; nullptr if the new
  // sound loses (all voices busy and none has a priority <= `priority`). Never allocates.
  [[nodiscard]] Voice * Allocate( uint32_t handle, int priority ) noexcept {
    auto   activeCount = size_t{ 0 };
    Voice * freeSlot   = nullptr;
    Voice * victim     = nullptr;
    for ( auto & voice : voices_ ) {
      if ( voice.state.handle == 0 ) {
        if ( !freeSlot ) freeSlot = &voice;
        continue;
      }
      if ( voice.state.ghost ) continue;
      ++activeCount;
      if ( !victim || IsBetterVictim( voice.state, victim->state ) ) victim = &voice;
    }

    Voice * slot = nullptr;
    if ( activeCount < POLYPHONY && freeSlot ) {
      slot = freeSlot;
    } else if ( victim && victim->state.priority <= priority ) {
      if ( freeSlot ) { // Keep the stolen voice's tail alive as a ghost, fading fast.
        *freeSlot = *victim;
        freeSlot->state.ghost = true;
        freeSlot->BeginFastRelease();
      }
      slot = victim; // If there was no spare slot the old voice is cut: a click, but never a stall.
    }
    if ( !slot ) return nullptr;

    *slot                  = Voice{};
    slot->state.handle     = handle;
    slot->state.priority   = priority;
    slot->state.startOrder = ++startCounter_;
    return slot;
  }
};

}
```

### 5.2 Panning laws

A mono voice is placed in the stereo field by giving each channel a **gain**. The question is what those gains should be as the pan position `p` moves from `-1` (hard left) to `+1` (hard right).

- **Linear:** `L = ( 1 - p ) / 2`, `R = ( 1 + p ) / 2`. At centre each channel is 0.5: the *total power* (`L^2 + R^2`) is `0.5` at the centre but `1` at the sides, so a sound pulled to the middle is 3 dB quieter than one at the edge: a "hole in the middle".
- **Constant power** (equal power): `L = cos( theta )`, `R = sin( theta )` with `theta` running from `0` to `pi / 2`. `L^2 + R^2 = 1` everywhere, so loudness is steady. Centre gains are `0.707` each (-3 dB). This is the usual game-audio choice.
- **-4.5 dB compromise:** the geometric mean of the two laws; centre at about -4.5 dB. Used by many mixing consoles because stereo sources, when summed to mono, add *coherently* (amplitudes, not powers) and so jump 3 dB at the centre under a constant-power law, but only 1.5 dB with this compromise.

```cpp
namespace skye::audio {

struct PanGains {
  float left;
  float right;
};

// Constant-power pan. pan in [-1, 1]: -1 hard left, 0 centre, +1 hard right.
[[nodiscard]] inline PanGains PanConstantPower( float pan ) noexcept {
  const auto angle = ( std::clamp( pan, -1.0f, 1.0f ) + 1.0f ) * 0.25f * PI; // 0 .. pi/2
  return { std::cos( angle ), std::sin( angle ) };
}

// -4.5 dB law: the geometric mean of the linear and constant-power laws.
[[nodiscard]] inline PanGains PanCompromise( float pan ) noexcept {
  const auto p      = std::clamp( pan, -1.0f, 1.0f );
  const auto linear = PanGains{ 0.5f * ( 1.0f - p ), 0.5f * ( 1.0f + p ) };
  const auto power  = PanConstantPower( p );
  return { std::sqrt( linear.left * power.left ), std::sqrt( linear.right * power.right ) };
}

}
```
Panning only changes level between ears. For wider, more natural placement add a tiny **inter-aural delay** (up to about 0.6 ms) to the far channel and a gentle high-cut on it, or render to a multichannel output spec for surround; both are refinements. A 2D game usually derives pan from the emitter's horizontal screen position and attenuates by distance.

### 5.3 Mixing and gain staging

**Mixing is addition.** The output sample is the sum of every voice's sample, times gains. The craft is in the gains.

- Voices are *added*, so the sum can exceed 1. Count on it: 8 voices at 0.5 each peak at 4.0 if they happen to align.
- Estimating the sum: `N` unrelated, equally loud voices add in power: `sqrt( N )` times one voice (RMS). `N` identical voices add in amplitude: `N` times. Real mixes land in between; peaks are the issue, not the average.
- **Gain staging** is deciding where the headroom lives. A reasonable plan: per-voice gain around `0.2 to 0.3` (so one typical voice sits near -12 dBFS), a master gain, and a **limiter** (5.4) at the end as the safety net that catches the rare pile-up without changing the sound the rest of the time. Do not use the master gain to fight clipping: if the limiter works constantly, lower the per-voice levels.
- Mix in **linear amplitude, in float**, never in integers (no overflow, no rounding), and let the limiter bring the result into range once, at the end.
- Where gains are applied: per voice (the sound's own volume), per category or **bus** (music, effects, UI: sum voices into a bus, apply the bus gain, then sum the buses), then master. Buses let an options menu offer three volume sliders and let a pause menu duck the effects bus.
- Keep a **NaN/inf guard** at the end of the chain. A single `NaN` (from a division by zero, a `sqrt` of a negative, an unstable filter) turns every later sample it touches into `NaN` and, in a filter or delay with feedback, poisons its state forever. The audio device then gets garbage (usually silence, sometimes an extremely loud burst). Replace non-finite samples with 0 before the output and, in debug builds, assert so the source can be found.

```cpp
namespace skye::audio {

// Replaces NaN and infinity with silence. The last line of defence before the device.
[[nodiscard]] inline float Sanitise( float x ) noexcept { return std::isfinite( x ) ? x : 0.0f; }

}
```

### 5.4 Soft clipping and limiting

When the sum exceeds full scale something has to give. **Hard clipping** (clamping to `+-1`) flattens the waveform's peaks; it creates harsh odd harmonics and, being a non-linear process, **aliasing**. Two better tools:

**Soft clipping (waveshaping).** Pass the sample through a smooth saturating curve: small signals are almost unchanged, large ones approach the ceiling gently. `tanh( x )` is the textbook curve (it adds odd harmonics that fall off quickly, perceived as warm saturation). A cheap polynomial: `y = x - ( 4 / 27 ) x^3` for `|x| <= 1.5`, constant `+-1` beyond; it has slope 1 at the origin and slope 0 exactly at `+-1.5`, so the join is smooth. Soft clipping is *distortion by design*: use it as a style choice or a last-ditch safety, not on every signal. Because it generates harmonics it can alias; oversample if it matters.

**Limiter.** A limiter lowers the *gain* (not the waveform's shape) when the level would exceed a ceiling, then restores it. Lowering gain is linear, so it adds no harmonics, as long as the gain changes slowly relative to the signal (a few milliseconds). The problem is the attack: to catch a peak the gain must already be low *when it arrives*. A **look-ahead** limiter solves that by delaying the audio by a short time `L` and using the extra knowledge of what is coming. The sketch below is a brick-wall limiter built from three ideas:

1. Per frame, the gain needed so that this frame's peak (taken across both channels, so the stereo image does not shift) is exactly at the ceiling: `target = min( 1, ceiling / peak )`.
2. The minimum of those targets over the last `L` frames: this makes the gain dip begin `L` frames *before* the loud frame reaches the output.
3. The average of the last `L` of those minima: smoothing the dip into a ramp. Because the average is over the same `L` frames the minimum covers, the smoothed gain at the output moment is never higher than the target for the frame being output (proved in the comment), so **the output never exceeds the ceiling**.

The audio is delayed by `L - 1` frames (63 frames, 1.3 ms, here). The loops cost about `3 * L` operations per frame: trivial at `L = 64`. (A production limiter keeps the running minimum with a monotonic deque and the running sum incrementally, making it independent of `L`.)

```cpp
namespace skye::audio {

inline float SoftClipTanh( float x ) noexcept { return std::tanh( x ); }

inline float SoftClipCubic( float x ) noexcept {
  const auto c = std::clamp( x, -1.5f, 1.5f );
  return c - ( 4.0f / 27.0f ) * c * c * c;
}

// Look-ahead brick-wall limiter for interleaved stereo.
class Limiter {
public:
  static constexpr int LOOKAHEAD = 64; // Frames of window; the added latency is LOOKAHEAD - 1 frames.

private:
  float                                ceiling_;
  std::array<float, LOOKAHEAD * 2>     delay_{};      // Interleaved audio ring.
  std::array<float, LOOKAHEAD>         targets_{};    // Per-frame required gain.
  std::array<float, LOOKAHEAD>         minima_{};     // Running minimum of `targets_` windows.
  int                                  position_{ 0 };

public:
  explicit Limiter( float ceiling = 0.95f ) noexcept
    : ceiling_{ ceiling } {
    targets_.fill( 1.0f );
    minima_.fill( 1.0f );
  }

  // In place. Sample n of the output is sample n - ( LOOKAHEAD - 1 ) of the input, scaled by gain[ n ].
  // Proof that |out| <= ceiling: let g[n] be the average of minima[ n - L + 1 .. n ]. Each of those minima is
  // the minimum over a window of L targets that contains the target of frame n - ( L - 1 ), so each is <= that
  // target, so g[n] <= target[ n - ( L - 1 ) ], which scales that frame's peak to <= ceiling.
  void Process( std::span<float> interleaved ) noexcept {
    for ( size_t i = 0; i + 1 < interleaved.size(); i += CHANNELS ) {
      const auto left  = interleaved[i];
      const auto right = interleaved[i + 1];
      const auto peak  = std::max( std::fabs( left ), std::fabs( right ) );

      targets_[position_] = peak > ceiling_ ? ceiling_ / peak : 1.0f;

      auto minimum = 1.0f;
      for ( const auto target : targets_ )
        minimum = std::min( minimum, target );
      minima_[position_] = minimum;

      auto sum = 0.0f;
      for ( const auto value : minima_ )
        sum += value;
      const auto gain = sum / static_cast<float>( LOOKAHEAD );

      // Store the newest frame, then read the one written LOOKAHEAD - 1 frames ago.
      delay_[position_ * 2]     = left;
      delay_[position_ * 2 + 1] = right;
      const auto read           = ( position_ + 1 ) % LOOKAHEAD;
      interleaved[i]            = delay_[read * 2] * gain;
      interleaved[i + 1]        = delay_[read * 2 + 1] * gain;

      position_ = read;
    }
  }
};

}
```

---

## 6. Delay-based effects

A **delay line** is a circular buffer: write the newest sample, read one written `D` samples ago. It is the building block of echoes, chorus, flanging, comb filters and reverb. Everything is an arrangement of delays, gains and feedback.

```cpp
namespace skye::audio {

// A circular buffer delay. Size it once, on the main thread; never resize it.
class DelayLine {
private:
  std::vector<float> buffer_;
  size_t             writeIndex_{ 0 };

  [[nodiscard]] size_t Mask() const noexcept { return buffer_.size() - 1; }

public:
  explicit DelayLine( size_t maxDelayFrames )
    : buffer_( std::bit_ceil( maxDelayFrames + 2 ), 0.0f ) {} // Power of two: wrap with a mask.

  void Write( float x ) noexcept {
    buffer_[writeIndex_] = x;
    writeIndex_          = ( writeIndex_ + 1 ) & Mask();
  }

  // The sample passed to Write() `delay` calls ago (delay >= 1). Call before Write() to get exactly `delay`.
  [[nodiscard]] float Read( size_t delay ) const noexcept { return buffer_[( writeIndex_ - delay ) & Mask()]; }

  // Fractional delay by linear interpolation: for chorus/flanger/vibrato (a modulated delay), where integer
  // steps would make zipper noise.
  [[nodiscard]] float ReadFractional( float delay ) const noexcept {
    const auto whole    = static_cast<size_t>( delay );
    const auto fraction = delay - static_cast<float>( whole );
    return Read( whole ) + ( Read( whole + 1 ) - Read( whole ) ) * fraction;
  }
};

}
```

**Echo.** Feed the delayed output back into the input, attenuated by `feedback < 1`: each repeat is `feedback` times the one before. `feedback = 0.5` loses 6 dB per repeat (about 10 repeats to -60 dB); `feedback >= 1` never decays and **is unstable** (grows forever). A low-pass **in the loop** makes each repeat darker, as in a real room or tape echo, and tames feedback build-up of high frequencies.

```cpp
namespace skye::audio {

class Echo {
private:
  DelayLine line_;
  size_t    delayFrames_;
  float     feedback_;
  float     mix_;
  OnePole   damping_{};

public:
  Echo( float delaySeconds, float feedback, float mix, float dampingHz )
    : line_{ static_cast<size_t>( delaySeconds * SAMPLE_RATE ) }
    , delayFrames_{ std::max<size_t>( 1, static_cast<size_t>( delaySeconds * SAMPLE_RATE ) ) }
    , feedback_{ std::clamp( feedback, 0.0f, 0.98f ) } // Never reach 1.
    , mix_{ mix } {
    damping_.SetCutoff( dampingHz );
  }

  [[nodiscard]] float Process( float x ) noexcept {
    const auto delayed = line_.Read( delayFrames_ );
    line_.Write( x + feedback_ * damping_.Lowpass( delayed ) );
    return x + mix_ * delayed;
  }
};

}
```

**Chorus and flanger.** A short delay (a few to 30 ms) whose length is slowly modulated by an LFO (`ReadFractional`), mixed with the dry signal. Short delays (1-10 ms) give flanging's sweeping comb filter; longer ones (15-30 ms) give chorus's thickening.

**Reverb (overview).** A room's reverberation is thousands of echoes arriving ever more densely and darker until they decay. Modelling it exactly is expensive; **Schroeder's** classic 1962 approximation uses a few recursive filters:
- A bank of parallel **feedback comb filters** (delay `D`, feedback `g`) with different, mutually prime-ish delay lengths (about 25 to 40 ms). Each is a series of decaying echoes spaced `D` apart; the bank's combined echo pattern is dense and irregular, which fools the ear. The decay time to -60 dB (`RT60`) of one comb is about `D * 3 / -log10( g )`: `D = 25 ms`, `g = 0.84` gives about 1 s. A one-pole low-pass inside each comb's loop ("damping") makes high frequencies die faster than low ones, as in real rooms.
- A short chain of **allpass filters** (delay, with feedback 0.5) in series: they have flat frequency response but smear the *phase*, increasing the echo density without colouring the tone.

Below is a compact **Freeverb-style** (Jezar's public-domain design) mono reverb: four combs in parallel and two allpasses in series, with Freeverb's delay lengths (given at 44.1 kHz, scaled to the engine's rate). It is plenty for a game's "big room" or "cave" effect on a send bus; for a nicer reverb look at Dattorro's plate design.

```cpp
namespace skye::audio {

// Feedback comb with a low-pass in the loop (Freeverb).
class FeedbackComb {
private:
  std::vector<float> buffer_;
  size_t             index_{ 0 };
  float              feedback_;
  float              damping_;
  float              store_{ 0.0f };

public:
  FeedbackComb( size_t length, float feedback, float damping )
    : buffer_( length, 0.0f )
    , feedback_{ feedback }
    , damping_{ damping } {}

  [[nodiscard]] float Process( float input ) noexcept {
    const auto output = buffer_[index_];
    store_            = output * ( 1.0f - damping_ ) + store_ * damping_;
    buffer_[index_]   = input + store_ * feedback_;
    if ( ++index_ >= buffer_.size() ) index_ = 0;
    return output;
  }
};

class Allpass {
private:
  std::vector<float> buffer_;
  size_t             index_{ 0 };

public:
  explicit Allpass( size_t length )
    : buffer_( length, 0.0f ) {}

  [[nodiscard]] float Process( float input ) noexcept {
    const auto buffered = buffer_[index_];
    buffer_[index_]     = input + buffered * 0.5f;
    if ( ++index_ >= buffer_.size() ) index_ = 0;
    return buffered - input;
  }
};

class Reverb {
private:
  std::array<FeedbackComb, 4> combs_;
  std::array<Allpass, 2>      allpasses_;
  float                       wet_;

  [[nodiscard]] static size_t Scaled( int lengthAt44100 ) noexcept {
    return static_cast<size_t>( lengthAt44100 ) * SAMPLE_RATE / 44100;
  }

public:
  // roomSize and damping in [0, 1]; wet in [0, 1].
  Reverb( float roomSize, float damping, float wet )
    : combs_{ FeedbackComb{ Scaled( 1116 ), 0.7f + 0.28f * roomSize, 0.4f * damping },
              FeedbackComb{ Scaled( 1188 ), 0.7f + 0.28f * roomSize, 0.4f * damping },
              FeedbackComb{ Scaled( 1277 ), 0.7f + 0.28f * roomSize, 0.4f * damping },
              FeedbackComb{ Scaled( 1356 ), 0.7f + 0.28f * roomSize, 0.4f * damping } }
    , allpasses_{ Allpass{ Scaled( 556 ) }, Allpass{ Scaled( 441 ) } }
    , wet_{ wet } {}

  [[nodiscard]] float Process( float x ) noexcept {
    auto sum = 0.0f;
    for ( auto & comb : combs_ )
      sum += comb.Process( x * 0.25f ); // Input scaled so four combs sum to unit gain.
    for ( auto & allpass : allpasses_ )
      sum = allpass.Process( sum );
    return x * ( 1.0f - wet_ ) + sum * wet_;
  }
};

}
```
Effects such as echo and reverb belong on a **send bus** (many voices feed one shared effect), not per voice: the memory and CPU are paid once. Their buffers are allocated at construction (on the main thread), never on the audio thread. Remember an effect's *tail*: if you pause or free the effect when the last voice ends, the echo is cut dead.

---

## 7. A parametric sound-effect generator

The classic retro sound-effect generators (the original **sfxr** by Tomas Pettersson, and descendants such as bfxr and jsfxr) show how far a handful of parameters goes: one oscillator, a pitch slide, an envelope and two filters make a jump, a coin, a laser, an explosion or a hit. The design is attractive for a game because a sound is then a small **parameter struct** (about 25 floats): trivially stored in a data file, edited by hand or a tool, randomised or mutated to make variants, and rendered deterministically from the struct plus a seed.

The generator below is in that spirit but uses physical units (Hz, semitones, seconds, octaves) instead of sfxr's normalised sliders, which makes every parameter's effect predictable. **[Design choice]**: the parameter set, the units and the algorithm are this guide's; they are not sfxr's file format.

### 7.1 The parameters

| Parameter | Unit | Effect and implementation |
|---|---|---|
| `wave` | enum | The oscillator: `Square`, `Saw`, `Sine`, `Triangle` (PolyBLEP, 4.3) or `Noise` (pitched noise: sample-and-hold white noise refreshed once per cycle, 4.4). Square is the retro default; noise is for explosions, hits, hiss. |
| `baseFrequency` | Hz | Starting pitch. For `Noise`, the refresh rate: low is a rumble, high a hiss. |
| `minFrequency` | Hz | If the sweep drops below this, the sound ends early (fast fade). `0` disables it. Lets a downward slide cut itself off at a natural point. |
| `slide` | semitones/s | Pitch speed. Positive rises ("jump"), negative falls ("laser"). Linear in semitones, so exponential in Hz. |
| `slideAcceleration` | semitones/s^2 | Change of the slide speed: curves the sweep (a "boing" that speeds up or a "swoop" that slows). |
| `arpDelay`, `arpSemitones` | s, semitones | After `arpDelay` the pitch jumps by `arpSemitones` once ("arpeggio"): the two-note "coin". `arpDelay = 0` disables it. |
| `vibratoDepth`, `vibratoRate` | semitones, Hz | A sine LFO on pitch (4.8). |
| `duty`, `dutySweep` | 0..1, 1/s | Pulse width of `Square` and its drift per second. A narrow duty is thin and nasal; sweeping it gives a phasing, "animated" tone. Clamped to 0.05..0.95. |
| `attack`, `sustain`, `decay` | s | The amplitude envelope: ramp up over `attack`, hold over `sustain`, ramp linearly to zero over `decay`. Total length is their sum. |
| `punch` | 0..1+ | Extra gain at the start of the sustain, easing down to 1: `1 + ( 1 - t ) * 2 * punch`, `t` running 0..1 over the sustain. Gives hits a transient "thump". |
| `lowpassCutoff`, `lowpassSweep`, `lowpassResonance` | Hz, octaves/s, Q | A resonant low-pass (SVF, 4.7), its cutoff multiplied per second by `2^sweep`. Downward sweeps ("closing filter") make explosions and lasers. `20000` with no sweep bypasses the filter. |
| `highpassCutoff`, `highpassSweep` | Hz, octaves/s | A high-pass: removes low rumble and thins the sound. |
| `repeatPeriod` | s | If non-zero, restart the pitch slide and arpeggio every period while the envelope continues: a "ratatat" or siren. |
| `volume` | 0..1 | Output gain. |
| `seed` | integer | Seeds the sound's random generator (noise, and the preset variation). |

### 7.2 The algorithm, per sample

1. **Pitch.** Advance the slide: `slideRate += slideAcceleration * dt; pitch += slideRate * dt` (all in semitones). Add `arpSemitones` once past `arpDelay`, plus vibrato `depth * sin( 2 pi f_v t )`, plus the per-play transpose. Frequency `= baseFrequency * 2^( semitones / 12 )`. If it fell below `minFrequency`, begin a fast fade-out.
2. **Oscillator.** `Oscillator::Next` (or the pitched-noise hold) at that frequency and the current `duty`.
3. **Filters.** The low-pass then high-pass SVF; cutoffs are updated every 32 samples (a multiplication by `2^( sweep * dt * 32 )`, then `Svf::Set`), because `tan` is expensive and a cutoff does not need audio-rate resolution.
4. **Envelope.** Piecewise linear: attack, sustain (with punch), decay; when the decay ends the voice is finished and its slot is freed.
5. **Fast fade.** Multiplies in a linear 128-frame fade-out once triggered (by a stop command, by being stolen, or by `minFrequency`).
6. **Output.** `sample * envelope * fade`, panned with constant-power gains and added to the mix.

### 7.3 Determinism

A sound must be **reproducible**: the same parameter struct and seed produce the same samples every time, so that designers can tune it, bug reports can be replayed, and tests can pin it down. The rules the code follows:
- All randomness comes from `Pcg32` seeded by `SfxParams::seed`; never `rand()`, `std::random_device`, the clock or an address.
- No `std::*_distribution` (implementation-defined output across standard libraries).
- Time is counted in integer sample indices and phases accumulate in `double`; none of it depends on the real time the callback happens to run.
- Voice behaviour does not depend on the block size the callback uses: each sample is computed independently of how the stream is chunked.

Floating point sets the limit: the same binary on the same CPU reproduces *bit-identical* output, but different compilers, optimisation flags (fast-math, FMA contraction), or maths libraries (`sin`, `exp2` and `tan` are not required to be correctly rounded) may differ in the last bits. Treat cross-platform equality as "perceptually identical, within a small tolerance"; reserve bit-exact comparison for golden tests built with a fixed toolchain.

### 7.4 The code

```cpp
namespace skye::audio {

enum class SfxWave : uint8_t { Square, Saw, Sine, Triangle, Noise };

// A sound effect as data. Plain and trivially copyable: store it in files, pass it by value in commands.
struct SfxParams {
  SfxWave wave{ SfxWave::Square };

  float baseFrequency{ 440.0f };   // Hz
  float minFrequency{ 0.0f };      // Hz; 0 = off
  float slide{ 0.0f };             // semitones / s
  float slideAcceleration{ 0.0f }; // semitones / s^2
  float arpDelay{ 0.0f };          // s; 0 = off
  float arpSemitones{ 0.0f };
  float vibratoDepth{ 0.0f };      // semitones
  float vibratoRate{ 0.0f };       // Hz

  float duty{ 0.5f };              // 0.05 .. 0.95
  float dutySweep{ 0.0f };         // per second

  float attack{ 0.003f };          // s
  float sustain{ 0.1f };           // s
  float decay{ 0.2f };             // s
  float punch{ 0.0f };

  float lowpassCutoff{ 20000.0f }; // Hz
  float lowpassSweep{ 0.0f };      // octaves / s
  float lowpassResonance{ 0.7071f };
  float highpassCutoff{ 20.0f };   // Hz
  float highpassSweep{ 0.0f };     // octaves / s

  float repeatPeriod{ 0.0f };      // s; 0 = off
  float volume{ 0.5f };
  uint32_t seed{ 1 };
};
static_assert( std::is_trivially_copyable_v<SfxParams> );

// One playing instance of an SfxParams. Trivially copyable, so the voice pool can duplicate it as a ghost.
class SfxVoice {
public:
  VoiceState state{};

private:
  static constexpr int CONTROL_INTERVAL = 32;  // Frames between filter coefficient updates.
  static constexpr int FADE_FRAMES      = 128; // About 2.7 ms.

  SfxParams  params_{};
  Oscillator oscillator_{};
  Phasor     noisePhasor_{};
  Phasor     vibratoPhasor_{};
  Pcg32      rng_{};
  Svf        lowpass_{};
  Svf        highpass_{};

  float    noiseValue_{ 0.0f };
  float    gainLeft_{ 0.0f };
  float    gainRight_{ 0.0f };
  float    transpose_{ 0.0f };   // Semitones, from the play command.
  float    pitch_{ 0.0f };       // Semitones accumulated by the slide.
  float    slideRate_{ 0.0f };   // Semitones / s.
  float    duty_{ 0.5f };
  float    lowpassHz_{ 20000.0f };
  float    highpassHz_{ 20.0f };
  float    fade_{ 1.0f };
  bool     fading_{ false };
  bool     finished_{ true };
  bool     useLowpass_{ false };
  bool     useHighpass_{ false };
  uint64_t sampleIndex_{ 0 };    // Frames since start.
  uint64_t pitchIndex_{ 0 };     // Frames since the last pitch restart (repeat).
  uint64_t attackEnd_{ 0 };      // Envelope boundaries, in frames.
  uint64_t sustainEnd_{ 0 };
  uint64_t decayEnd_{ 0 };
  uint64_t arpFrames_{ 0 };
  uint64_t repeatFrames_{ 0 };

  [[nodiscard]] static uint64_t Frames( float seconds ) noexcept {
    return static_cast<uint64_t>( std::max( 0.0f, seconds ) * SAMPLE_RATE );
  }

  void UpdateFilters() noexcept {
    if ( useLowpass_ ) lowpass_.Set( lowpassHz_, params_.lowpassResonance );
    if ( useHighpass_ ) highpass_.Set( highpassHz_, 0.7071 );
  }

  [[nodiscard]] float NextSample() noexcept {
    const auto dt = 1.0f / SAMPLE_RATE;

    // Repeat: restart the pitch slide, keep the envelope.
    if ( repeatFrames_ != 0 && pitchIndex_ >= repeatFrames_ ) {
      pitch_      = 0.0f;
      slideRate_  = params_.slide;
      pitchIndex_ = 0;
    }

    // Pitch, in semitones relative to the base frequency.
    slideRate_ += params_.slideAcceleration * dt;
    pitch_ += slideRate_ * dt;
    auto semitones = transpose_ + pitch_;
    if ( arpFrames_ != 0 && pitchIndex_ >= arpFrames_ ) semitones += params_.arpSemitones;
    if ( params_.vibratoRate > 0.0f ) {
      const auto phase = static_cast<float>( vibratoPhasor_.Advance( params_.vibratoRate / SAMPLE_RATE ) );
      semitones += params_.vibratoDepth * std::sin( TAU * phase );
    }
    const auto frequency = std::clamp( params_.baseFrequency * SemitonesToRatio( semitones ), 1.0f, 0.45f * SAMPLE_RATE );
    if ( params_.minFrequency > 0.0f && frequency < params_.minFrequency ) BeginFastRelease();

    // Oscillator.
    duty_ = std::clamp( duty_ + params_.dutySweep * dt, 0.05f, 0.95f );
    auto value = 0.0f;
    switch ( params_.wave ) {
    case SfxWave::Square:   value = oscillator_.Next( Waveform::Square, frequency, duty_ ); break;
    case SfxWave::Saw:      value = oscillator_.Next( Waveform::Saw, frequency ); break;
    case SfxWave::Sine:     value = oscillator_.Next( Waveform::Sine, frequency ); break;
    case SfxWave::Triangle: value = oscillator_.Next( Waveform::Triangle, frequency ); break;
    case SfxWave::Noise:
      noisePhasor_.Advance( frequency / SAMPLE_RATE );
      if ( noisePhasor_.Wrapped() ) noiseValue_ = rng_.NextSigned();
      value = noiseValue_;
      break;
    }

    // Filters. Sweep the cutoffs at control rate.
    if ( sampleIndex_ % CONTROL_INTERVAL == 0 ) {
      lowpassHz_  = std::clamp( lowpassHz_ * std::exp2( params_.lowpassSweep * dt * CONTROL_INTERVAL ), 20.0f, 20000.0f );
      highpassHz_ = std::clamp( highpassHz_ * std::exp2( params_.highpassSweep * dt * CONTROL_INTERVAL ), 20.0f, 20000.0f );
      UpdateFilters();
    }
    if ( useLowpass_ ) value = lowpass_.Process( value ).low;
    if ( useHighpass_ ) value = highpass_.Process( value ).high;

    // Envelope.
    auto envelope = 0.0f;
    if ( sampleIndex_ < attackEnd_ ) {
      envelope = static_cast<float>( sampleIndex_ ) / static_cast<float>( attackEnd_ );
    } else if ( sampleIndex_ < sustainEnd_ ) {
      const auto t = static_cast<float>( sampleIndex_ - attackEnd_ ) / static_cast<float>( sustainEnd_ - attackEnd_ );
      envelope     = 1.0f + ( 1.0f - t ) * 2.0f * params_.punch;
    } else if ( sampleIndex_ < decayEnd_ ) {
      envelope = 1.0f - static_cast<float>( sampleIndex_ - sustainEnd_ ) / static_cast<float>( decayEnd_ - sustainEnd_ );
    } else {
      finished_ = true;
    }

    if ( fading_ ) {
      fade_ -= 1.0f / FADE_FRAMES;
      if ( fade_ <= 0.0f ) {
        fade_     = 0.0f;
        finished_ = true;
      }
    }

    ++sampleIndex_;
    ++pitchIndex_;
    return value * envelope * fade_;
  }

public:
  // gain: 0..1+ per-play volume; pan: -1..1; transpose: semitones.
  void Start( const SfxParams & params, float gain, float pan, float transpose ) noexcept {
    params_       = params;
    rng_          = Pcg32{ params.seed };
    oscillator_.Reset();
    noisePhasor_.Reset();
    vibratoPhasor_.Reset();
    lowpass_.Reset();
    highpass_.Reset();

    transpose_  = transpose;
    pitch_      = 0.0f;
    slideRate_  = params.slide;
    duty_       = params.duty;
    lowpassHz_  = params.lowpassCutoff;
    highpassHz_ = params.highpassCutoff;
    useLowpass_  = params.lowpassCutoff < 19999.0f || params.lowpassSweep != 0.0f;
    useHighpass_ = params.highpassCutoff > 21.0f || params.highpassSweep != 0.0f;
    UpdateFilters();

    const auto pans = PanConstantPower( pan );
    gainLeft_       = gain * params.volume * pans.left;
    gainRight_      = gain * params.volume * pans.right;

    attackEnd_    = std::max<uint64_t>( 1, Frames( params.attack ) ); // Never a zero-length attack: it would click.
    sustainEnd_   = attackEnd_ + Frames( params.sustain );
    decayEnd_     = sustainEnd_ + std::max<uint64_t>( 1, Frames( params.decay ) );
    arpFrames_    = Frames( params.arpDelay );
    repeatFrames_ = Frames( params.repeatPeriod );

    sampleIndex_ = 0;
    pitchIndex_  = 0;
    fade_        = 1.0f;
    fading_      = false;
    finished_    = false;
  }

  // Begins a 2.7 ms fade to silence, after which the voice finishes.
  void BeginFastRelease() noexcept {
    fading_         = true;
    state.releasing = true;
  }

  [[nodiscard]] bool Finished() const noexcept { return finished_; }

  // Adds this voice to `out` (interleaved stereo), for as many frames as it has left.
  void RenderAdd( std::span<float> out ) noexcept {
    for ( size_t i = 0; i + 1 < out.size() && !finished_; i += CHANNELS ) {
      const auto sample = NextSample();
      out[i] += sample * gainLeft_;
      out[i + 1] += sample * gainRight_;
    }
    if ( sampleIndex_ >= sustainEnd_ ) state.releasing = true; // In the decay tail: a cheap victim.
  }
};
static_assert( PoolVoice<SfxVoice> );

}
```

### 7.5 Presets

Each preset fills a `SfxParams` with typical values and then **varies** them by a seeded random amount, so that `MakePreset( Jump, 1 )` and `MakePreset( Jump, 2 )` are recognisably the same kind of sound but not identical, while `MakePreset( Jump, 1 )` is always exactly the same. What each does and why:

| Preset | Recipe | Why it sounds that way |
|---|---|---|
| **Jump** | Square, 330 Hz, `slide = +30` st/s, short sustain, 0.12 s decay | A fast upward pitch glide is the "boing" of leaving the ground; the square wave is the retro timbre. |
| **Coin** | Square, 988 Hz (B5), `arpDelay = 0.07`, `arpSemitones = +5` (to E6), long decay | Two quick notes a fourth apart: a pitch *jump* rather than a slide reads as a "bing", and the ringing decay says "metal". |
| **Laser** | Square, 1800 Hz, `slide = -50` st/s, `minFrequency = 180`, low-pass 6 kHz with resonance 2, duty sweeping | A fast downward sweep is the "pew"; the resonant low-pass adds zap; the duty sweep makes the tone move. |
| **Explosion** | Noise, 400 Hz refresh falling at -14 st/s, low-pass 3 kHz closing at -3 octaves/s, long sustain and decay, strong punch | Noise is the raw energy; the closing low-pass is the roll-off of a blast as it gets dull and distant; the punch is the initial thump. |
| **Hit** | Noise, 700 Hz falling at -30 st/s, very short sustain, 0.12 s decay, moderate punch, low-pass 5 kHz | A very short noise burst with a falling pitch: a thud with a little body. |

```cpp
namespace skye::audio {

enum class SfxPreset : uint8_t { Jump, Coin, Laser, Explosion, Hit };

// A preset with seeded variation. The same (preset, seed) pair always returns the same parameters.
[[nodiscard]] inline SfxParams MakePreset( SfxPreset preset, uint32_t seed ) noexcept {
  auto rng = Pcg32{ seed };
  // value * ( 1 +- amount ).
  auto vary = [&rng]( float value, float amount ) noexcept { return value * ( 1.0f + amount * rng.NextSigned() ); };

  auto p = SfxParams{};
  p.seed = seed;
  switch ( preset ) {
  case SfxPreset::Jump:
    p.wave          = SfxWave::Square;
    p.baseFrequency = vary( 330.0f, 0.10f );
    p.slide         = vary( 30.0f, 0.15f );
    p.attack        = 0.002f;
    p.sustain       = vary( 0.06f, 0.2f );
    p.decay         = vary( 0.12f, 0.2f );
    break;
  case SfxPreset::Coin:
    p.wave          = SfxWave::Square;
    p.baseFrequency = vary( 988.0f, 0.04f );
    p.arpDelay      = vary( 0.07f, 0.1f );
    p.arpSemitones  = 5.0f;
    p.attack        = 0.001f;
    p.sustain       = 0.06f;
    p.decay         = vary( 0.25f, 0.15f );
    p.highpassCutoff = 200.0f;
    break;
  case SfxPreset::Laser:
    p.wave             = SfxWave::Square;
    p.baseFrequency    = vary( 1800.0f, 0.15f );
    p.slide            = vary( -50.0f, 0.2f );
    p.minFrequency     = 180.0f;
    p.duty             = vary( 0.3f, 0.2f );
    p.dutySweep        = -0.8f;
    p.lowpassCutoff    = 6000.0f;
    p.lowpassResonance = 2.0f;
    p.sustain          = vary( 0.06f, 0.3f );
    p.decay            = vary( 0.18f, 0.3f );
    break;
  case SfxPreset::Explosion:
    p.wave          = SfxWave::Noise;
    p.baseFrequency = vary( 400.0f, 0.3f );
    p.slide         = vary( -14.0f, 0.3f );
    p.lowpassCutoff = vary( 3000.0f, 0.2f );
    p.lowpassSweep  = -3.0f;
    p.highpassCutoff = 30.0f;
    p.attack        = 0.005f;
    p.sustain       = vary( 0.25f, 0.3f );
    p.decay         = vary( 0.9f, 0.3f );
    p.punch         = 0.6f;
    p.volume        = 0.4f; // The punch envelope reaches 2.2, so 0.4 keeps the peak below 1.
    break;
  case SfxPreset::Hit:
    p.wave          = SfxWave::Noise;
    p.baseFrequency = vary( 700.0f, 0.2f );
    p.slide         = vary( -30.0f, 0.2f );
    p.lowpassCutoff = 5000.0f;
    p.attack        = 0.001f;
    p.sustain       = 0.02f;
    p.decay         = vary( 0.12f, 0.2f );
    p.punch         = 0.3f;
    break;
  }
  return p;
}

// Renders a sound to completion (or `maxSeconds`), as interleaved stereo. For tests and tools: it allocates.
[[nodiscard]] inline std::vector<float> RenderSfxOffline( const SfxParams & params, float maxSeconds = 4.0f ) {
  auto voice = SfxVoice{};
  voice.Start( params, 1.0f, 0.0f, 0.0f );

  auto samples = std::vector<float>( static_cast<size_t>( maxSeconds * SAMPLE_RATE ) * CHANNELS, 0.0f );
  auto written = size_t{ 0 };
  while ( !voice.Finished() && written < samples.size() ) {
    // Block size must not matter (7.3): render in awkward chunks on purpose.
    const auto count = std::min<size_t>( 100 * CHANNELS, samples.size() - written );
    voice.RenderAdd( std::span<float>{ samples.data() + written, count } );
    written += count;
  }
  samples.resize( written );
  return samples;
}

}
```

---

## 8. Threading: getting commands to the audio thread

Skye is single-threaded by design: no locks anywhere in the entity store or the event system. Audio breaks that by necessity: SDL calls your generator from its own thread (3.6), because the device must be fed on a hard schedule regardless of what the game is doing. The question for this chapter is how the game thread tells the audio thread "play this", "stop that", "master volume to 0.5" **without** introducing a lock, an allocation or a wait into the audio path.

First, the rules for data shared between the two threads **[Requirement]**:
- Two threads touching the same non-atomic memory with at least one writing, without synchronisation, is a data race: undefined behaviour in C++, and in practice torn values and impossible states. Every shared byte needs an owner or a synchronisation mechanism.
- The audio thread **owns** all the synthesis state (voices, filter memories, delay lines). The game thread never touches it directly.
- Data handed from the game thread to the audio thread is **immutable** after publication (the sound bank), or **copied** into a queue slot (commands).
- The audio thread never frees memory shared with the game thread (freeing is an allocator call, and may lock). To retire an object, send it back through a queue and let the game thread free it.

### 8.1 Three strategies

**A. Lock-free SPSC command queue (recommended).** A single-producer single-consumer ring buffer of small plain command structs. The game thread pushes; at the start of each render chunk the audio thread pops everything and applies it to its voices. No lock, no blocking on either side (a full queue means the producer drops or retries later; an empty queue means the consumer does nothing).

**B. `SDL_LockAudioStream` around shared state (3.8).** The game thread takes the stream's lock, modifies shared mutable state, and releases it. SDL holds the same lock while the callback runs, so the two are mutually exclusive. Easy to write and obviously correct, but it *blocks*: while the game thread holds the lock the callback waits for it (a long hold is an underrun), and while the callback runs (a few hundred microseconds) the game thread waits. It is acceptable for rare, tiny updates (a master volume) and not what you want for many commands per frame.

**C. Push model: the game thread generates and calls `SDL_PutAudioStreamData`.** Do not use a callback at all. Each frame the game thread tops the stream's queue up to a target depth by rendering audio itself. This removes the audio thread from *your* code entirely (the only code running there is SDL's own pull and conversion), so there is nothing to synchronise: synthesis state lives on the game thread. The price is latency and fragility: the queue must hold enough audio to cover the *longest possible gap* between game frames, and a hitch longer than that is an underrun.

| | A. SPSC queue + callback | B. Stream lock + callback | C. Push from game thread |
|---|---|---|---|
| Latency | Device buffer plus up to one render chunk (about 21 ms + 11 ms with the defaults) | Same as A | Device buffer plus the queue target, which must exceed a worst-case frame (typically 50 to 100 ms) |
| Command-to-sound jitter | Up to one chunk (about 10 ms at 512 frames) | Same as A | One frame of the game loop plus the queue depth; a new sound is audible only after the already-queued audio plays |
| Immunity to game hitches | High: audio keeps rendering through a 200 ms frame (decaying sounds continue) | High | Low: a hitch longer than the queue depth is a dropout |
| Deadline pressure | Rendering must finish within the device buffer period, on SDL's thread | Same, plus lock waits | Rendering is on the game thread and counts against frame time |
| Complexity | Moderate: a queue type, memory-ordering care, command structs | Low | Lowest: no threading |
| Main risk | Subtle memory-ordering mistakes; unbounded work inside the callback | Priority inversion, a long hold starving the audio thread | Underruns after frame spikes; latency |
| Emscripten (no thread) | Works unchanged (producer and consumer share a thread) | Works | Works |

Recommendation **[Design choice]**: **A**. It matches the engine's grain (the game thread talks to systems through events; the audio system turns an event into a command) and keeps audio glitch-free through frame spikes, which a game *will* have (loading, window drags, breakpoints: `MAX_FRAME_DELTA` exists for precisely these). Use C for an early prototype or a tool where simplicity beats latency. Use B only for the odd rarely changing scalar.

### 8.2 The SPSC ring buffer, and why the memory orders are what they are

The queue stores items in a power-of-two array and keeps two monotonically increasing counters: `tail` (the next slot to write; owned by the producer) and `head` (the next slot to read; owned by the consumer). The slot index is the counter masked by `capacity - 1`. The queue is empty when `head == tail` and full when `tail - head == capacity`. Counters are `size_t` and wrap harmlessly.

The correctness argument is one **release/acquire pair per direction**:
- *Producer publishes data.* It writes the item into `buffer[ tail & mask ]` with ordinary stores, then does `tail.store( tail + 1, release )`. The consumer does `tail.load( acquire )`. If the consumer sees the new `tail`, the acquire/release pairing guarantees it also sees the item's bytes: the release "publishes" everything written before it.
- *Consumer frees the slot.* It reads the item, then `head.store( head + 1, release )`. The producer's `head.load( acquire )` that sees the new `head` is therefore guaranteed that the consumer has finished reading that slot before the producer overwrites it.
- Each thread reads its *own* counter with `relaxed`: nobody else writes it.

Details that matter: the two counters sit on separate cache lines (`alignas( 64 )`), or the cores would fight over a shared line (**false sharing**) even though they never write the same variable; the items must be trivially copyable (a `memcpy`-able slot, no destructors running on the wrong thread); and there must be exactly **one** producer thread and **one** consumer thread. Two producers (say gameplay code and a UI thread both pushing) break it; funnel them through the single game thread or use a multi-producer queue.

```cpp
namespace skye::audio {

template <class T, size_t CAPACITY>
  requires( std::has_single_bit( CAPACITY ) && std::is_trivially_copyable_v<T> )
class SpscQueue {
private:
  static constexpr size_t MASK       = CAPACITY - 1;
  static constexpr size_t CACHE_LINE = 64;

  // (MSVC reports warning C4324 for the padding that alignas adds: it is the intent.)
  alignas( CACHE_LINE ) std::atomic<size_t> head_{ 0 }; // Next slot to read. Written by the consumer only.
  alignas( CACHE_LINE ) std::atomic<size_t> tail_{ 0 }; // Next slot to write. Written by the producer only.
  alignas( CACHE_LINE ) std::array<T, CAPACITY> buffer_{};

public:
  // Producer thread only. Returns false if the queue is full (the item is NOT stored).
  [[nodiscard]] bool TryPush( const T & value ) noexcept {
    const auto tail = tail_.load( std::memory_order_relaxed );
    const auto head = head_.load( std::memory_order_acquire );
    if ( tail - head == CAPACITY ) return false;
    buffer_[tail & MASK] = value;
    tail_.store( tail + 1, std::memory_order_release );
    return true;
  }

  // Consumer thread only. Returns false if the queue is empty.
  [[nodiscard]] bool TryPop( T & out ) noexcept {
    const auto head = head_.load( std::memory_order_relaxed );
    const auto tail = tail_.load( std::memory_order_acquire );
    if ( head == tail ) return false;
    out = buffer_[head & MASK];
    head_.store( head + 1, std::memory_order_release );
    return true;
  }
};

}
```

Policy when the queue is full **[Design choice]**: drop the new command and count it (the game thread keeps a counter and logs it in debug builds). Blocking is not an option, and a sound effect lost during a pile-up is the least bad outcome. Size the queue for a worst case (256 commands is generous: the audio thread drains it every few milliseconds). Treat `Stop` and `SetMasterGain` as more important than `Play`: if they fail, retry next frame.

### 8.3 Commands, the mixer and the game-thread front end

The vocabulary between the threads is a small closed set of plain structs. Note what is *not* in a command: pointers into game memory (they could dangle), strings, anything with a destructor. Sounds are referred to by index into a **bank** of `SfxParams` that is built before audio starts and never modified while the device runs (immutable shared data needs no synchronisation). To change a sound while running (hot reload, an editor), put the new `SfxParams` *by value* in the command: it is a few dozen floats.

The audio-thread side, `SfxMixer`, is an `AudioRenderer` (3.6). Each `Render` call (one chunk of at most 512 frames) does, in order: drain commands, clear the output, add every active voice, apply the smoothed master gain with a NaN guard, and run the limiter. Draining at the start of every chunk bounds the command-to-sound delay to one chunk.

```cpp
namespace skye::audio {

enum class CommandKind : uint8_t { Play, Stop, StopAll, SetMasterGain };

struct Command {
  CommandKind kind{ CommandKind::Play };
  uint32_t    handle{ 0 };   // Play, Stop: the playback instance.
  uint32_t    soundID{ 0 };  // Play: index into the bank.
  float       volume{ 1.0f }; // Play: gain. SetMasterGain: the new gain.
  float       pan{ 0.0f };   // Play
  float       pitch{ 0.0f }; // Play: transpose in semitones.
  int         priority{ 0 }; // Play
};
static_assert( std::is_trivially_copyable_v<Command> );

using CommandQueue = SpscQueue<Command, 256>;

// The audio-thread half. Owns all synthesis state; the game thread only ever touches the queue.
class SfxMixer final : public AudioRenderer {
public:
  static constexpr size_t POLYPHONY = 24;

private:
  CommandQueue &                     commands_; // Consumer end: only Render() pops.
  std::span<const SfxParams>         bank_;     // Immutable while the device runs.
  VoicePool<SfxVoice, POLYPHONY>     voices_{};
  Limiter                            limiter_{};
  SmoothedValue                      masterGain_{ 0.8f, 0.01f };
  std::atomic<uint32_t>              activeVoices_{ 0 }; // Read by the game thread for debug overlays.

  void Handle( const Command & command ) noexcept {
    switch ( command.kind ) {
    case CommandKind::Play:
      if ( command.soundID < bank_.size() )
        if ( auto * voice = voices_.Allocate( command.handle, command.priority ) )
          voice->Start( bank_[command.soundID], command.volume, command.pan, command.pitch );
      break;
    case CommandKind::Stop:
      if ( auto * voice = voices_.Find( command.handle ) ) voice->BeginFastRelease();
      break;
    case CommandKind::StopAll:
      for ( auto & voice : voices_.Voices() )
        if ( voice.state.handle != 0 ) voice.BeginFastRelease();
      break;
    case CommandKind::SetMasterGain:
      masterGain_.SetTarget( command.volume );
      break;
    }
  }

public:
  SfxMixer( CommandQueue & commands, std::span<const SfxParams> bank )
    : commands_{ commands }
    , bank_{ bank } {}

  [[nodiscard]] uint32_t ActiveVoices() const noexcept { return activeVoices_.load( std::memory_order_relaxed ); }

  void Render( std::span<float> out ) noexcept override {
    auto command = Command{};
    while ( commands_.TryPop( command ) )
      Handle( command );

    std::fill( out.begin(), out.end(), 0.0f );

    auto active = uint32_t{ 0 };
    for ( auto & voice : voices_.Voices() ) {
      if ( voice.state.handle == 0 ) continue;
      voice.RenderAdd( out );
      if ( voice.Finished() )
        voice.state.handle = 0; // Free the slot. No allocation, no destructor to run.
      else
        ++active;
    }
    activeVoices_.store( active, std::memory_order_relaxed );

    for ( size_t i = 0; i + 1 < out.size(); i += CHANNELS ) {
      const auto gain = masterGain_.Next();
      out[i]          = Sanitise( out[i] * gain );
      out[i + 1]      = Sanitise( out[i + 1] * gain );
    }
    limiter_.Process( out );
  }
};

}
```

The game-thread side owns the queue, the bank, the mixer and the output, in the order that makes destruction safe: the output (member declared last) is destroyed first, which stops the callbacks; only then do the mixer, bank and queue go away. It hands out **handles** so that a `Stop` can name a sound before the audio thread has even started it.

```cpp
namespace skye::audio {

// The game-thread API. All methods must be called from one thread (the game thread): it is the queue's only producer.
class SfxPlayer {
private:
  CommandQueue           commands_{};
  std::vector<SfxParams> bank_;
  SfxMixer               mixer_;
  AudioOutput            output_; // Last: destroyed first, stopping the callback.
  uint32_t               nextHandle_{ 1 };
  uint32_t               dropped_{ 0 };

  bool Send( const Command & command ) noexcept {
    if ( commands_.TryPush( command ) ) return true;
    ++dropped_;
    return false;
  }

public:
  explicit SfxPlayer( std::vector<SfxParams> bank )
    : bank_{ std::move( bank ) }
    , mixer_{ commands_, bank_ }
    , output_{ mixer_ } {
    output_.Start();
  }

  SfxPlayer( const SfxPlayer & )             = delete; // The mixer and the callback hold references into *this.
  SfxPlayer & operator=( const SfxPlayer & ) = delete;

  // Returns a handle for Stop(), or 0 if the command queue was full.
  uint32_t Play( uint32_t soundID, float volume = 1.0f, float pan = 0.0f, float pitch = 0.0f, int priority = 0 ) noexcept {
    const auto handle = nextHandle_;
    if ( !Send( Command{ CommandKind::Play, handle, soundID, volume, pan, pitch, priority } ) ) return 0;
    if ( ++nextHandle_ == 0 ) nextHandle_ = 1; // 0 means "none".
    return handle;
  }

  void Stop( uint32_t handle ) noexcept { Send( Command{ CommandKind::Stop, handle } ); }
  void StopAll() noexcept { Send( Command{ CommandKind::StopAll } ); }
  void SetMasterGain( float gain ) noexcept { Send( Command{ CommandKind::SetMasterGain, 0, 0, gain } ); }

  [[nodiscard]] uint32_t ActiveVoices() const noexcept { return mixer_.ActiveVoices(); }
  [[nodiscard]] uint32_t DroppedCommands() const noexcept { return dropped_; }
};

}
```

Going the other way (audio thread to game thread: "this sound finished", a level meter, a loop point) uses a second SPSC queue with the roles reversed, or a plain `std::atomic` for a single number such as `ActiveVoices()` above. Never a callback from the audio thread into game code.

### 8.4 Sample-accurate timing and the nanosecond clock

With the design above a command takes effect at the next chunk boundary, up to about 10 ms after the game thread pushed it, plus a jitter equal to the chunk size. For sound effects that is inaudible. For anything where timing is *musical* (a rhythm game, sequenced music, tight multi-sound events) commands need a **target time**.

Skye's time is integer nanoseconds on one clock. The audio thread measures time in **sample frames**, counting every frame it renders (`framesRendered`). The conversion is `frames = ns * fs / 1e9`, but `ns * 48000` overflows 64 bits after about 53 hours, so split the division (exact, and safe for any non-negative nanosecond count):

```cpp
namespace skye::audio {

// Converts a non-negative duration to sample frames without overflow.
[[nodiscard]] constexpr uint64_t NanosecondsToFrames( std::chrono::nanoseconds duration ) noexcept {
  constexpr auto NS_PER_SECOND = uint64_t{ 1'000'000'000 };
  const auto     ns            = static_cast<uint64_t>( duration.count() );
  return ( ns / NS_PER_SECOND ) * SAMPLE_RATE + ( ns % NS_PER_SECOND ) * SAMPLE_RATE / NS_PER_SECOND;
}

static_assert( NanosecondsToFrames( std::chrono::seconds{ 1 } ) == SAMPLE_RATE );
static_assert( NanosecondsToFrames( std::chrono::milliseconds{ 10 } ) == SAMPLE_RATE / 100 );

}
```
To schedule on the game's clock: each game frame the audio thread publishes `framesRendered` (an atomic) and the game thread pairs it with the clock reading it took at the same moment. These anchor pairs give an affine map between the two clocks (their rates differ slightly: hardware crystals, never exactly 48 000 Hz of the other's idea of a second). A command then carries `startFrame = anchorFrames + NanosecondsToFrames( targetTime - anchorTime )`, and the mixer, when it drains a command whose `startFrame` falls inside the chunk, starts that voice at the corresponding offset into the chunk (a voice started mid-chunk renders only the tail of the chunk). Everything stays integer: no floating-point time, no drift accumulating in a `float` of seconds. The cost is more state and more care; start without it.

### 8.5 The push model, for comparison

Strategy C needs no threads and no queue: a renderer is run on the game thread and its output pushed. `SDL_GetAudioStreamQueued` is the gauge: keep it above a target, topping up in chunks. Note the guard against a failing call (`-1`) and the cap on chunks per call: without them a persistent error becomes an infinite loop on the game thread.

```cpp
namespace skye::audio {

// Strategy C: no callback; the game thread keeps the stream topped up. Call Pump() once per frame.
class PushOutput {
private:
  AudioSubsystem  subsystem_;
  AudioRenderer & renderer_;
  std::array<float, MAX_RENDER_FRAMES * CHANNELS> scratch_{};
  StreamPtr       stream_;
  int             targetBytes_;

public:
  // `targetMilliseconds` must exceed your worst-case frame time, or the stream underruns.
  PushOutput( AudioRenderer & renderer, int targetMilliseconds )
    : renderer_{ renderer }
    , targetBytes_{ targetMilliseconds * SAMPLE_RATE / 1000 * FRAME_BYTES } {
    stream_.reset( SDL_OpenAudioDeviceStream( SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &OUTPUT_SPEC, nullptr, nullptr ) );
    if ( !stream_ ) Fail( "SDL_OpenAudioDeviceStream" );
    if ( !SDL_ResumeAudioStreamDevice( stream_.get() ) ) Fail( "SDL_ResumeAudioStreamDevice" );
  }

  PushOutput( const PushOutput & )             = delete;
  PushOutput & operator=( const PushOutput & ) = delete;

  void Pump() noexcept {
    constexpr auto MAX_CHUNKS_PER_CALL = 32;
    for ( auto chunk = 0; chunk < MAX_CHUNKS_PER_CALL; ++chunk ) {
      const auto queued = SDL_GetAudioStreamQueued( stream_.get() );
      if ( queued < 0 || queued >= targetBytes_ ) return;

      const auto frames = std::min( MAX_RENDER_FRAMES, ( targetBytes_ - queued ) / FRAME_BYTES + 1 );
      const auto block  = std::span<float>{ scratch_.data(), static_cast<size_t>( frames * CHANNELS ) };
      renderer_.Render( block );
      if ( !SDL_PutAudioStreamData( stream_.get(), block.data(), frames * FRAME_BYTES ) ) return;
    }
  }
};

}
```

---

## 9. Fitting it into Skye (design proposal)

> **This chapter is a proposal.** Nothing in it exists in Skye today. It records how the pieces above could fit the engine's existing shape, so that the design can be discussed before code is written. Class names, file locations and signatures are suggestions.

### 9.1 What the engine already does that audio should match

From `docs/index.md`, `App.hpp`, `FrameTime.hpp` and `Event.hpp`:
- **Swappable backends.** Platform, window, storage, clock and renderer sit behind virtual interfaces with an SDL implementation (`skye/sdl`) and mocks (`skye/testing`). Audio should follow: an abstract `AudioSystem`, an SDL implementation, a mock.
- **Systems own their data and talk through typed events.** Events are small trivially copyable structs delivered by `EventSystem::ProcessEvents()`. A "play this sound" request is exactly such an event.
- **`AppContext` is the dependency hand-out.** It holds references to the registry, events, input, windows, renderer, config and clock. An audio system would be another member, created by the app runner, destroyed after the game.
- **Errors that cannot be recovered go through `util::Fail`**; the engine builds with and without exceptions. Missing audio hardware is *recoverable* and must not go through `Fail`.
- **One clock, integer nanoseconds.** `FrameTime::now` and `Clock::Now()` are `std::chrono::nanoseconds`; `FrameTime::delta` is clamped to `MAX_FRAME_DELTA`.
- **Single-threaded, no locks**, with testability without a window.

### 9.2 Proposed layout

```text
skye/include/skye/audio/AudioSystem.hpp   the interface: SoundID, PlayHandle, PlaySoundEvent, AudioSystem, NullAudioSystem
skye/include/skye/audio/dsp/*.hpp         the DSP of chapters 4-7 (Phasor, Oscillator, Svf, SfxParams, SfxVoice ...)
                                          header-only or in the core library; NO SDL dependency
skye/sdl/include/skye/sdl/SDLAudioSystem.hpp
skye/sdl/src/SDLAudioSystem.cpp           the SDL implementation: subsystem, device, stream, callback, queue, mixer
skye/testing/include/skye/testing/MockAudioSystem.hpp   records Play/Stop calls for game tests
```
The split that matters: **everything that synthesises sound is SDL-free and testable offline; only the delivery of the result to a device is SDL.** That is the same shape as the engine's other backends (an interface, an SDL implementation, a mock) and gives the same benefits: unit tests need no device, and the SDL layer is thin enough to review by eye.

### 9.3 The interface (a sketch that does compile)

```cpp
namespace skye::audio {

// Identifies a sound in the bank, by index. Stable for the life of the program.
struct SoundID {
  uint32_t value{ 0 };
  friend bool operator==( SoundID, SoundID ) = default;
};

// Identifies one playing instance, for stopping it. Zero means "none".
struct PlayHandle {
  uint32_t value{ 0 };
  friend bool operator==( PlayHandle, PlayHandle ) = default;
};

struct PlayOptions {
  float volume{ 1.0f };
  float pan{ 0.0f };      // -1 left .. +1 right.
  float pitch{ 0.0f };    // Semitones.
  int   priority{ 0 };
};

// What gameplay queues on the EventSystem to make a sound. Trivially copyable, as EventSystem requires.
struct PlaySoundEvent {
  SoundID     sound;
  PlayOptions options;
};
static_assert( std::is_trivially_copyable_v<PlaySoundEvent> );

// Game-thread audio interface. All methods are for the game thread only.
class AudioSystem {
public:
  virtual ~AudioSystem() = default;

  virtual PlayHandle Play( SoundID sound, const PlayOptions & options ) = 0;
  virtual void       Stop( PlayHandle handle )                          = 0;
  virtual void       StopAll()                                          = 0;
  virtual void       SetMasterVolume( float volume )                    = 0;

  // Once per frame: apply device changes, publish statistics.
  virtual void Update( std::chrono::nanoseconds now ) = 0;
};

// Used when there is no audio device (or in headless runs): accepts everything, plays nothing.
class NullAudioSystem final : public AudioSystem {
public:
  PlayHandle Play( SoundID, const PlayOptions & ) override { return {}; }
  void       Stop( PlayHandle ) override {}
  void       StopAll() override {}
  void       SetMasterVolume( float ) override {}
  void       Update( std::chrono::nanoseconds ) override {}
};

}
```

The SDL implementation would wrap the pieces of this guide: `SDLAudioSystem` holds an `SfxPlayer`-like object (queue, bank, mixer, output), implements `AudioSystem`, and also `EventListener<PlaySoundEvent>` so that `OnEvent( const PlaySoundEvent & )` becomes `Play( event.sound, event.options )`. Sketch of the Skye glue (this block uses Skye types and is therefore not part of the compiled translation unit):

```text
class SDLAudioSystem final : public audio::AudioSystem, public EventListener<audio::PlaySoundEvent> {
public:
  SDLAudioSystem( EventSystem & events, std::vector<audio::SfxParams> bank );   // subscribes to events
  ~SDLAudioSystem();                                                           // unsubscribes, stops the stream
  void OnEvent( const audio::PlaySoundEvent & event ) override;
  ...
};

// Gameplay:      events.Queue( audio::PlaySoundEvent{ SoundID{ JUMP }, { .pan = PanFor( position ) } } );
// Construction:  AppContext gains   audio::AudioSystem & audio;
```

### 9.4 Design points

**Ownership and lifetime.** `AppContext` gains `audio::AudioSystem & audio`; the app runner creates the audio system before the game and destroys it after. `EventSystem` requires that it outlive every listener, so the audio system must be created *after* the `EventSystem` and destroyed *before* it, and must unsubscribe in its destructor (existing rule from `Event.hpp`). Inside the SDL system, the member order of 8.3 applies: output last, so the callback stops before the data it uses disappears.

**Sounds by ID.** A sound bank maps `SoundID` (an index) to an `SfxParams`; games register their sounds at start-up (or load them from the config system, since `SfxParams` is a plain struct of numbers: ideal for a config file or a small binary asset). Names can map to IDs in game code with `constexpr SoundID` constants. The bank is immutable while the device runs (8.3). Recorded sounds (WAV, 3.11) would be a second kind of bank entry, played by a voice type that reads a decoded buffer; both kinds share the voice pool, limiter and master gain.

**Triggering.** Gameplay systems queue `PlaySoundEvent` on the `EventSystem`; the audio system listens. This keeps gameplay code ignorant of audio and makes game tests simple: assert on the events queued, or run with `MockAudioSystem` and assert on the plays recorded. Spatialisation (pan and volume from an emitter's position relative to the camera) belongs in a thin system that reads components and queues the event with computed `pan` and `volume`.

**Per-frame.** `Update( frame.now )` runs once per frame, from the game loop, on the game thread: apply volume changes from options, publish statistics, log counters when debugging, forward any device change. The platform event loop forwards `SDL_EVENT_AUDIO_DEVICE_*` events (3.9) to it.

**Failure without exceptions.** Opening the device can fail for ordinary reasons. The factory that builds the SDL audio system returns a `NullAudioSystem` (and logs the SDL error) when `SDL_InitSubSystem( SDL_INIT_AUDIO )` or `SDL_OpenAudioDeviceStream` fails, so the game runs silently rather than aborting. `util::Fail` is reserved for programmer errors (an out-of-range `SoundID` in a debug build). Nothing in the audio thread throws: every function it calls is `noexcept` and allocation-free.

**Time.** All engine-facing times are `std::chrono::nanoseconds`. The audio thread counts frames. `NanosecondsToFrames` (8.4) is the only conversion, done on the game thread, in integers.

**Options and configuration.** Master, effects and music volumes belong in the options and config system (volumes saved as floats; apply as `gain = volume^2` or similar, chapter 2). `Update` pushes `SetMasterGain` when they change; the smoothed master gain on the audio side prevents zipper noise.

**Testing.** Three layers. (1) DSP unit tests: render a sound offline with `RenderSfxOffline` and assert on properties (length, peak below 1, no `NaN`, determinism for a seed, expected spectral peak), with no SDL and no device. (2) Game logic against `MockAudioSystem`. (3) An integration smoke test of the SDL layer using SDL's `dummy` audio driver (`SDL_SetHint( SDL_HINT_AUDIO_DRIVER, "dummy" )` before init): it has devices and runs callbacks at real-time pace but plays nothing, so CI machines without sound cards can still test device lifetime, shutdown order and command flow.

**No-exceptions and sanitizers.** The `no-exceptions` build configurations must compile the audio code; do not use `throw`, `std::function`-with-allocation in the audio path, or exceptions from SDL wrappers. AddressSanitizer is useful for finding lifetime bugs between the callback and its owner (use the dummy driver); remember it distorts timing, so do not measure performance under it.

### 9.5 A future browser (Emscripten) build

SDL's Emscripten audio driver (`src/audio/emscripten/SDL_emscriptenaudio.c`) shapes what changes:
- **There is no separate audio thread.** The driver creates a Web Audio `ScriptProcessorNode` and SDL's playback iteration (and so your stream callback) runs from the JavaScript audio callback, on the **same thread as the game loop**. Consequences: the SPSC queue still works (producer and consumer simply never run concurrently), `SDL_LockAudioStream` never contends, but audio rendering now costs *frame time* and a slow callback stalls the page. Keep voice counts modest, and prefer larger buffers there (higher latency, fewer callbacks). Never spawn threads, block, or `Sleep` in audio code. (The `ScriptProcessorNode` interface is deprecated in the Web Audio specification in favour of `AudioWorklet`; that is general knowledge, not something in this repository, and a later SDL may change the implementation without changing the API.)
- **The audio context needs a user gesture.** Browsers start an `AudioContext` *suspended* until the user interacts with the page ("autoplay policy"). The SDL driver handles this: while the context is suspended it still calls your callback on a timer but discards the output so the game keeps progressing, and it calls `resume()` once the page has had user activation (`navigator.userActivation.hasBeenActive`). Therefore: do not tie game logic to the audio clock (the callbacks run during the silence too); do not expect a sound triggered before the first click to be audible (a title screen with a "click to start" is the usual solution, and it is also the right moment to create sounds that must be heard); and test by actually loading the page fresh.
- **Files.** `SDL_LoadWAV_IO` over a memory or fetched asset still works; there is no synchronous file access, so assets must be embedded or preloaded. Procedural sounds avoid the issue entirely (a point in their favour for the web).
- **Atomics and alignment** work unchanged; the lock-free queue needs no change.

---

## 10. Debugging and verification

Audio bugs are hard because they are transient, you cannot pause the device to look at them, and "wrong" is judged by ear. The remedy is to get the signal *out* of the real-time world as early as possible: into a buffer, a file, a plot, a number.

### 10.1 Render offline first

Because the synthesis code has no SDL dependency, you can call it from a test or a tool with no device: render into a `std::vector<float>`, then examine it. Every bug that does not depend on the device (nearly all synthesis bugs) is found faster this way, deterministically, with the debugger, under a sanitizer. `RenderSfxOffline` (7.5) does this for one sound. A standing set of checks worth writing for each sound: length within bounds; no `NaN` or `inf`; peak below 1 (or the ceiling); the last samples at (near) zero (no click at the end); the first sample near zero (no click at the start); identical output for identical seeds.

### 10.2 Record the output to a WAV and look at it

Write the rendered buffer to a `.wav` file and open it in a waveform editor (Audacity is the common free one). Zoom to the sample level to see a click as a vertical jump; use the spectrogram view to see aliasing as slanting lines folding back down; use "Plot Spectrum" for a precise spectrum. A 16-bit PCM writer is short, and a RIFF header is just 44 bytes (the code assumes a little-endian host, as every Skye target is):

```cpp
namespace skye::audio {

static_assert( std::endian::native == std::endian::little );

namespace detail {

inline void AppendBytes( std::vector<uint8_t> & bytes, const void * data, size_t count ) {
  const auto * begin = static_cast<const uint8_t *>( data );
  bytes.insert( bytes.end(), begin, begin + count );
}
inline void AppendU16( std::vector<uint8_t> & bytes, uint16_t value ) { AppendBytes( bytes, &value, sizeof value ); }
inline void AppendU32( std::vector<uint8_t> & bytes, uint32_t value ) { AppendBytes( bytes, &value, sizeof value ); }

}

// Writes interleaved float samples as a 16-bit PCM WAV file. For tools and tests only: it allocates and does I/O.
inline bool WriteWav16( const char * path, std::span<const float> interleaved, int channels, int sampleRate ) {
  const auto dataBytes = static_cast<uint32_t>( interleaved.size() * sizeof( int16_t ) );

  auto bytes = std::vector<uint8_t>{};
  bytes.reserve( 44 + dataBytes );
  detail::AppendBytes( bytes, "RIFF", 4 );
  detail::AppendU32( bytes, 36 + dataBytes );
  detail::AppendBytes( bytes, "WAVEfmt ", 8 );
  detail::AppendU32( bytes, 16 );                                       // fmt chunk size
  detail::AppendU16( bytes, 1 );                                        // PCM
  detail::AppendU16( bytes, static_cast<uint16_t>( channels ) );
  detail::AppendU32( bytes, static_cast<uint32_t>( sampleRate ) );
  detail::AppendU32( bytes, static_cast<uint32_t>( sampleRate * channels * 2 ) ); // bytes per second
  detail::AppendU16( bytes, static_cast<uint16_t>( channels * 2 ) );    // bytes per frame
  detail::AppendU16( bytes, 16 );                                       // bits per sample
  detail::AppendBytes( bytes, "data", 4 );
  detail::AppendU32( bytes, dataBytes );
  for ( const auto sample : interleaved ) {
    const auto clipped = std::clamp( sample, -1.0f, 1.0f ); // Clipping here, and only here, is deliberate.
    const auto value   = static_cast<int16_t>( std::lround( clipped * 32767.0f ) );
    detail::AppendBytes( bytes, &value, sizeof value );
  }

  auto * io = SDL_IOFromFile( path, "wb" );
  if ( !io ) return false;
  const auto written = SDL_WriteIO( io, bytes.data(), bytes.size() );
  const auto closed  = SDL_CloseIO( io );
  return closed && written == bytes.size();
}

}
```
To capture what the **real device** received instead (including SDL's conversion and any device quirks), run with `SDL_AUDIO_DRIVER=disk`: SDL writes the final audio to `sdlaudio.raw` (3.2); import it as raw data with the format the log reported. If the offline WAV is right and the disk capture wrong, the fault is in delivery (format, commands, threading), not synthesis.

### 10.3 Visualise: waveforms and spectra

- **Waveform.** Dump a few hundred samples as text and plot them (any plotting tool). Look for: discontinuities (clicks), flat-topped peaks (clipping), an offset from zero (DC), unexpected periodicity.
- **Spectrum.** A **Fourier transform** converts a block of samples into energy per frequency; the *fast* version (FFT) needs a block length that is a power of two. Always multiply the block by a **window** first (a **Hann** window is a good default) or the block edges leak energy across all bins and hide small components. Bin `k` has frequency `k * fs / N`; the usual unit is dB relative to full scale. A pure sine shows as one peak, a saw as a comb of harmonics falling `6 dB` per octave, white noise as a flat floor, pink noise as a floor sloping down `3 dB` per octave, aliasing as peaks *between* the harmonics. The code below is a straightforward radix-2 FFT, enough for tools:

```cpp
namespace skye::audio {

// In-place iterative radix-2 FFT. data.size() must be a power of two.
inline void Fft( std::vector<std::complex<double>> & data ) {
  const auto n = data.size();
  for ( size_t i = 1, j = 0; i < n; ++i ) { // Bit-reversal permutation.
    auto bit = n >> 1;
    for ( ; j & bit; bit >>= 1 )
      j ^= bit;
    j ^= bit;
    if ( i < j ) std::swap( data[i], data[j] );
  }
  for ( size_t length = 2; length <= n; length <<= 1 ) {
    const auto angle = -2.0 * std::numbers::pi / static_cast<double>( length );
    const auto step  = std::complex<double>{ std::cos( angle ), std::sin( angle ) };
    for ( size_t start = 0; start < n; start += length ) {
      auto twiddle = std::complex<double>{ 1.0, 0.0 };
      for ( size_t k = 0; k < length / 2; ++k ) {
        const auto even = data[start + k];
        const auto odd  = data[start + k + length / 2] * twiddle;
        data[start + k]              = even + odd;
        data[start + k + length / 2] = even - odd;
        twiddle *= step;
      }
    }
  }
}

// Magnitude spectrum in dB relative to a full-scale sine, N/2 bins (bin k = k * SAMPLE_RATE / N). Hann-windowed.
// `mono.size()` must be a power of two.
[[nodiscard]] inline std::vector<float> SpectrumDb( std::span<const float> mono ) {
  const auto n    = mono.size();
  auto       data = std::vector<std::complex<double>>( n );
  auto       sum  = 0.0; // Sum of window values: normalises so a full-scale sine reads 0 dB.
  for ( size_t i = 0; i < n; ++i ) {
    const auto window = 0.5 - 0.5 * std::cos( 2.0 * std::numbers::pi * static_cast<double>( i ) / static_cast<double>( n ) );
    data[i]           = mono[i] * window;
    sum += window;
  }
  Fft( data );

  auto result = std::vector<float>( n / 2 );
  for ( size_t k = 0; k < n / 2; ++k ) {
    const auto magnitude = 2.0 * std::abs( data[k] ) / sum;
    result[k]            = static_cast<float>( 20.0 * std::log10( std::max( magnitude, 1.0e-12 ) ) );
  }
  return result;
}

// Energy (dB below the total) in bins that are NOT near a multiple of `fundamental`. Low = clean, high = aliasing.
[[nodiscard]] inline float InharmonicDb( std::span<const float> mono, float fundamental ) {
  const auto spectrum = SpectrumDb( mono );
  const auto binHz    = static_cast<float>( SAMPLE_RATE ) / static_cast<float>( mono.size() );
  auto       harmonic = 0.0;
  auto       other    = 0.0;
  for ( size_t k = 1; k < spectrum.size(); ++k ) {
    const auto power   = std::pow( 10.0, spectrum[k] / 10.0 );
    const auto ratio   = static_cast<float>( k ) * binHz / fundamental;
    const auto distance = std::fabs( ratio - std::round( ratio ) ) * fundamental / binHz; // In bins.
    ( distance <= 3.0f ? harmonic : other ) += power;
  }
  return static_cast<float>( 10.0 * std::log10( std::max( other, 1.0e-20 ) / std::max( harmonic + other, 1.0e-20 ) ) );
}

}
```
Experiment worth running once: render a 5 kHz saw with the naive formula (4.2) and with `Oscillator` (4.3), and compare `InharmonicDb`; the naive one's spectrum shows the folded partials at 23, 18, 13 kHz and so on predicted in 4.2. Measured on this guide's code (32 768 samples, bins within 3 of a harmonic counted as harmonic), in dB of inharmonic energy relative to the total:

| Saw frequency | Naive | `Oscillator` (PolyBLEP) |
|---|---|---|
| 440 Hz | -19.5 | -34.4 |
| 1234 Hz | -15.1 | -30.5 |
| 2345 Hz | -12.4 | -28.4 |
| 3456 Hz | -10.3 | -24.0 |
| 5000 Hz | -8.9 | -22.2 |

`SawWavetable` at 5 kHz read -40.8 dB, which is this metric's floor (a perfectly harmonic signal also measures about -41 dB, from window leakage). Two cautions when running the experiment: choose frequencies that do *not* divide the sample rate (at 1000 Hz or 2000 Hz and 48 kHz the folded partials land exactly on harmonics and the metric cannot see them; they are also less objectionable), and treat the numbers as relative, since they depend on the window and the tolerance.

### 10.4 Measure callback timing

The real-time budget is concrete: a callback that must supply `B` frames has `B / fs` seconds, minus SDL's conversion and the OS scheduler's variance. 1024 frames at 48 kHz is 21.3 ms, a 512-frame chunk 10.7 ms. Measure the **worst case**, not the average: an average of 10 % load that occasionally spikes to 110 % is a dropout. Wrap the renderer in a timer that records into atomics the game thread reads. Do it in an optimised build (a Debug build can be 10 to 50 times slower and says nothing), on the target hardware.

```cpp
namespace skye::audio {

// Decorates an AudioRenderer with timing statistics, readable from any thread.
class TimedRenderer final : public AudioRenderer {
private:
  AudioRenderer &       inner_;
  uint64_t              frequency_{ SDL_GetPerformanceFrequency() };
  std::atomic<uint64_t> calls_{ 0 };
  std::atomic<uint64_t> overBudget_{ 0 };
  std::atomic<uint64_t> worstMicros_{ 0 };
  std::atomic<uint32_t> worstLoadPermille_{ 0 }; // 1000 = used the whole buffer period.

public:
  explicit TimedRenderer( AudioRenderer & inner )
    : inner_{ inner } {}

  void Render( std::span<float> out ) noexcept override {
    const auto begin = SDL_GetPerformanceCounter();
    inner_.Render( out );
    const auto end = SDL_GetPerformanceCounter();

    const auto seconds = static_cast<double>( end - begin ) / static_cast<double>( frequency_ );
    const auto budget  = static_cast<double>( out.size() / CHANNELS ) / SAMPLE_RATE;
    const auto micros  = static_cast<uint64_t>( seconds * 1.0e6 );
    const auto load    = static_cast<uint32_t>( 1000.0 * seconds / budget );

    calls_.fetch_add( 1, std::memory_order_relaxed );
    if ( seconds > budget ) overBudget_.fetch_add( 1, std::memory_order_relaxed );
    // Single writer (the audio thread), so a plain load-compare-store is enough for a running maximum.
    if ( micros > worstMicros_.load( std::memory_order_relaxed ) ) worstMicros_.store( micros, std::memory_order_relaxed );
    if ( load > worstLoadPermille_.load( std::memory_order_relaxed ) ) worstLoadPermille_.store( load, std::memory_order_relaxed );
  }

  [[nodiscard]] uint64_t Calls() const noexcept { return calls_.load( std::memory_order_relaxed ); }
  [[nodiscard]] uint64_t OverBudget() const noexcept { return overBudget_.load( std::memory_order_relaxed ); }
  [[nodiscard]] uint64_t WorstMicros() const noexcept { return worstMicros_.load( std::memory_order_relaxed ); }
  [[nodiscard]] uint32_t WorstLoadPermille() const noexcept { return worstLoadPermille_.load( std::memory_order_relaxed ); }
};

}
```
Use it as the `AudioRenderer` passed to `AudioOutput`, wrapping the real mixer; display `WorstLoadPermille()` in a debug overlay. A budget rule of thumb: keep the worst chunk under about 25 % of its period, to leave room for slower machines, thermal throttling and scheduler jitter. Also watch `SDL_GetAudioStreamQueued` in a push design (3.5).

Another useful tool is a **golden-hash** regression test: hash the rendered samples and compare with a stored value to detect *unintended changes* to a sound. It only holds on a fixed toolchain (7.3):

```cpp
namespace skye::audio {

// FNV-1a over the bit patterns of the samples.
[[nodiscard]] inline uint64_t HashSamples( std::span<const float> samples ) noexcept {
  auto hash = uint64_t{ 14695981039346656037ULL };
  for ( const auto sample : samples ) {
    const auto bits = std::bit_cast<uint32_t>( sample );
    for ( int i = 0; i < 4; ++i ) {
      hash ^= ( bits >> ( 8 * i ) ) & 0xFFu;
      hash *= 1099511628211ULL;
    }
  }
  return hash;
}

}
```

### 10.5 Listening tests

Numbers do not replace ears, and ears need a method:
- **Use headphones and speakers**; defects hide on one or the other. Set the level low *and* moderately loud (clicks are masked by loud sounds; low-level noise is masked in loud rooms).
- **Loop the sound** and listen for the tick at the loop point. Retrigger it rapidly: stolen-voice clicks and level build-up show up.
- **A/B against a reference**: bypass one stage (filter, limiter) with a flag and compare. Change one thing at a time.
- **Sweep the parameters** to the extremes (cutoff 20 Hz and 20 kHz, `Q` of 0.1 and 20, pitch at the Nyquist edge): numeric blow-ups happen at the ends of ranges.
- **Test tones** at known levels (a sine at 1 kHz, -12 dBFS) calibrate your gain staging by ear and by meter (3.10).
- **Play at the device's other sample rate** (set the OS output to 44.1 kHz) to exercise SDL's resampling path.

### 10.6 Common artefacts and their causes

| What you hear | Likely cause | Fix |
|---|---|---|
| A tick at the start or end of a sound | Non-zero first or last sample; zero-length attack or release | Fade in and out of at least 2 to 5 ms (4.10); never cut a voice abruptly |
| Ticks when a parameter changes | Stepped parameter (zipper noise) | Smooth it per sample (4.9) |
| Buzz at the game's frame rate (60 Hz) | Same, on a continuous parameter such as volume | Same |
| Periodic crackle or dropouts | Underrun: callback too slow, or a blocking call in it (a lock, allocation, logging); in the push model, queue too shallow | Measure (10.4); remove blocking calls; reduce voices; deepen the queue |
| Harsh, metallic whine on high notes that moves oppositely to pitch | Aliasing of saw/square or of FM | PolyBLEP or wavetables (4.3); limit FM index; oversample non-linearities |
| Constant harsh distortion on loud passages | Clipping: the sum exceeds 1 | Lower per-voice gain; limiter; check with the peak meter (3.10) |
| Distortion only when many sounds play | Same: headroom not planned | Gain staging (5.3) |
| Sound plays at the wrong pitch, too fast or too slow | Sample rate or channel count mismatch between data and stream spec | Check `SDL_AudioSpec` on both ends (3.4) |
| Loud broken noise instead of a tone | Wrong sample format (float written as `S16`, or the reverse) | Format of the stream's input spec (3.4) |
| Sound only on the left, or doubled in pitch | Mono data in a stereo stream or the reverse; frame/sample mix-up | Frames vs samples (chapter 2); `FRAME_BYTES` |
| A low "thump" when sounds start or stop, or a lost headroom | DC offset | DC blocker (4.10); find the source |
| Sudden total silence after a parameter change, or a burst of full-scale noise | `NaN`/`inf` in a filter or feedback path (unstable settings, divide by zero) | Clamp ranges (4.7); the `Sanitise` guard (5.3); assert on non-finite in debug; reset the filter state |
| CPU spikes after a sound fades to silence | Denormal numbers in filter/feedback tails | Snap tiny values to zero (4.9); flush-to-zero CPU mode |
| Sound delayed by a noticeable amount after the trigger | Large device buffer, deep push queue, or a long chunk | `SDL_GetAudioDeviceFormat` frames (3.3); the `SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES` hint; smaller queue |
| Nothing at all, no error | Device still paused; stream unbound; gain 0; wrong driver or device; muted | `SDL_AudioStreamDevicePaused` (3.7); log driver and device (3.1, 3.3); peak meter |
| Works in the editor but not after a device change | The default device changed and the app did not react to the format change | Handle device events (3.9) |
| Crash on exit, or in the callback after shutdown | Callback still running while its owner was destroyed | Destroy the stream first (3.5, 3.6); member order (3.12) |
| Different sound on each run | Unseeded or global randomness; time-dependent behaviour | Seeded `Pcg32` only (4.4, 7.3) |

### 10.7 SDL-side diagnostics

- `SDL_SetLogPriorities( SDL_LOG_PRIORITY_DEBUG )` or `SDL_LOGGING=audio=debug` for SDL's own messages (3.1).
- Log at start-up: SDL version, `SDL_GetCurrentAudioDriver()`, the device name and `SDL_GetAudioDeviceFormat` with the buffer size, and the stream's `SDL_GetAudioStreamFormat` source and destination (so you can see whether SDL is converting).
- Hints that change delivery for experiments (set *before* the device opens): `SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES` (device buffer size; many platforms ignore or adjust it), `SDL_HINT_AUDIO_DRIVER` (backend), `SDL_HINT_AUDIO_FREQUENCY`, `SDL_HINT_AUDIO_FORMAT` and `SDL_HINT_AUDIO_CHANNELS` (the defaults used when you pass no spec).
- `SDL_AUDIO_DRIVER=dummy` removes the hardware (and the sound) from the equation; `disk` captures the output (3.2).
- A debugger breakpoint in the callback starves the device and corrupts timing: prefer counters and logs from the game thread.

---

## 11. Glossary

- **Aliasing**: components above the Nyquist frequency folding back into the audible band as inharmonic tones.
- **Allpass filter**: a filter with a flat magnitude response that alters only phase; used in reverbs to thicken echoes.
- **Amplitude**: the size of a signal; for samples, the absolute value.
- **Attack**: the first stage of an envelope: the time to reach full level.
- **Audio thread**: the thread SDL owns that calls your stream callback.
- **Band-limited**: containing no frequencies above a stated limit (here, Nyquist).
- **Biquad**: a second-order IIR filter section with five coefficients.
- **Bin**: one output frequency of an FFT, `k * fs / N` Hz.
- **Buffer**: a block of audio frames handed to the device in one go; its length sets latency.
- **Bus**: a signal path that sums several sources so that one gain or effect applies to all.
- **Callback**: a function SDL calls on demand; here, the stream get callback.
- **Carrier / modulator**: in FM, AM and ring modulation, the signal being altered and the one altering it.
- **Channel**: one stream of samples for one speaker (left, right, ...).
- **Click**: a discontinuity heard as a tick.
- **Comb filter**: a filter made by adding a delayed copy of a signal to itself; its spectrum has regularly spaced notches or peaks.
- **Constant-power panning**: a panning law keeping total power equal at every position.
- **Cutoff frequency**: where a filter's response has fallen by 3 dB.
- **dB (decibel)**: a logarithmic ratio; `20 log10` of an amplitude ratio.
- **DC offset**: a constant added to a signal; zero frequency.
- **Decay**: the envelope stage falling from peak to the sustain level.
- **Denormal (subnormal) float**: a tiny floating-point number near zero that some CPUs process very slowly.
- **Duty cycle / pulse width**: the fraction of a cycle a pulse wave is high.
- **Envelope**: a time-varying gain shaping a sound's loudness (or another parameter).
- **FFT**: fast Fourier transform: the efficient algorithm for a signal's spectrum.
- **Feedback**: routing a system's output back to its input; with gain `>= 1` it is unstable.
- **FM / PM**: frequency (phase) modulation: varying a carrier's frequency (phase) with another signal.
- **Frame (sample frame)**: one sample for every channel at one instant.
- **Frequency**: cycles per second, in hertz.
- **Gain**: a multiplication factor on amplitude; `1` leaves it unchanged.
- **Gain staging**: planning levels through a chain so nothing clips and nothing is needlessly quiet.
- **Harmonic**: a component at an integer multiple of the fundamental.
- **Headroom**: the margin between the typical level and the maximum before clipping.
- **IIR (infinite impulse response)**: a filter with feedback, whose response never exactly ends.
- **Interleaved**: multichannel samples stored frame by frame (`L R L R ...`).
- **Latency**: the delay between a request for sound and hearing it.
- **LFO**: low-frequency oscillator, a sub-audio control signal.
- **Limiter**: a processor that keeps the level under a ceiling by reducing gain.
- **Logical device**: SDL's per-open handle onto a physical audio device.
- **Mixing**: adding signals together.
- **Modulation index**: in FM, the peak phase deviation; sets the number of sidebands.
- **Nyquist frequency**: half the sample rate; the highest representable frequency.
- **Octave**: a frequency ratio of 2.
- **Oscillator**: a generator of a periodic waveform.
- **Phase**: position within a cycle.
- **Phase accumulator**: a counter that adds the phase increment each sample.
- **Physical device**: a real audio output or input as reported by the OS.
- **PolyBLEP**: a polynomial correction that band-limits waveform discontinuities.
- **PRNG**: pseudo-random number generator.
- **Postmix**: SDL's hook on a device's final mixed output.
- **Resonance (Q)**: emphasis at a filter's cutoff.
- **Release**: the envelope stage after note-off.
- **Sample**: one number in one channel; also loosely a recorded sound.
- **Sample rate**: frames per second.
- **Semitone**: one twelfth of an octave.
- **SPSC**: single-producer single-consumer.
- **Steal (voice)**: reusing a busy voice for a new sound.
- **Sustain**: the envelope level held while a note is held.
- **Underrun (xrun)**: the device needing audio that was not ready.
- **Voice**: one independent playing sound instance.
- **Wavetable**: a stored single cycle of a waveform, read at a variable rate.
- **White / pink / brown noise**: noise with a flat spectrum, one falling 3 dB per octave, one falling 6 dB per octave.
- **Zipper noise**: audible stepping caused by applying a parameter in discrete jumps.

---

## 12. Further reading

**Digital signal processing and audio programming**
- Julius O. Smith III, *Introduction to Digital Filters*, *Mathematics of the DFT*, *Physical Audio Signal Processing* and *Spectral Audio Signal Processing*: free online books from CCRMA, Stanford (`https://ccrma.stanford.edu/~jos/`). The best single resource for the maths behind everything in chapters 4 to 6.
- Robert Bristow-Johnson, *Audio EQ Cookbook*: the source of the biquad recipes in 4.7 (published as a W3C Working Group Note, `https://www.w3.org/TR/audio-eq-cookbook/`).
- Vadim Zavalishin, *The Art of VA Filter Design* (Native Instruments, free PDF): the theory of the topology-preserving-transform filters used for the SVF.
- Andrew Simper (Cytomic), technical papers on the linear trapezoidal state variable filter.
- Will Pirkle, *Designing Software Synthesizer Plug-Ins in C++* and *Designing Audio Effect Plugins in C++*.
- Udo Zolzer (ed.), *DAFX: Digital Audio Effects*.
- Miller Puckette, *The Theory and Technique of Electronic Music* (free online).
- Curtis Roads, *The Computer Music Tutorial*.

**Oscillators and aliasing**
- Vesa Valimaki and Antti Huovilainen, "Antialiasing Oscillators in Subtractive Synthesis", *IEEE Signal Processing Magazine*, 2007.
- Tim Stilson and Julius O. Smith, "Alias-Free Digital Synthesis of Classic Analog Waveforms" (BLIT), ICMC 1996.
- Vesa Valimaki et al., "Alias-Suppressed Oscillators Based on Differentiated Polynomial Waveforms", 2010.
- Martin Finke's PolyBLEP oscillator write-up (the "Making Audio Plugins" series).
- John Chowning, "The Synthesis of Complex Audio Spectra by Means of Frequency Modulation", *Journal of the Audio Engineering Society*, 1973.

**Reverb and delay**
- Manfred Schroeder, "Natural Sounding Artificial Reverberation", 1962.
- Jezar's Freeverb (public domain source, widely mirrored).
- Jon Dattorro, "Effect Design" (Parts 1 to 3), *Journal of the Audio Engineering Society*, 1997.

**Game and procedural audio**
- Andy Farnell, *Designing Sound* (MIT Press): procedural sound design with Pure Data.
- Perry R. Cook, *Real Sound Synthesis for Interactive Applications*.
- Tomas Pettersson ("DrPetter"), **sfxr**: the original retro sound-effect generator; bfxr and jsfxr are descendants. Studying its parameter set shows what a minimal generator needs.

**Real-time programming and threading**
- Ross Bencina, "Real-time audio programming 101: time waits for nothing" (rossbencina.com).
- Dave Rowland and Fabian Renn-Giles, "Real-time 101" (ADC 2019 talk).
- Timur Doumler, "C++ in the Audio Industry" (CppCon 2015) and his later talks and writing on lock-free and real-time-safe C++.
- Herb Sutter, "atomic<> Weapons" (C++ and Beyond 2012): the memory-ordering model behind 8.2.

**Random numbers**
- M. E. O'Neill, "PCG: A Family of Simple Fast Space-Efficient Statistically Good Algorithms for Random Number Generation", 2014 (`https://www.pcg-random.org`).
- Paul Kellet, pink noise filter notes (musicdsp archive).

**SDL3**
- The SDL headers in this repository: `external/SDL/include/SDL3/SDL_audio.h` (the overview at its top is the best introduction), `SDL_hints.h` (every `SDL_HINT_AUDIO_*`), `SDL_events.h` (`SDL_AudioDeviceEvent`).
- `external/SDL/docs/README-migration.md`, section `SDL_audio.h`: how SDL3 audio differs from SDL2.
- SDL's own audio source under `external/SDL/src/audio/` (`SDL_audio.c`, `SDL_audiocvt.c`), which settles most "what actually happens" questions.
