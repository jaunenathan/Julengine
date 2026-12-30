![julengine](https://i.imgur.com/lxicqKl.png)

# julengine

A vocal pitch correction (autotune) plugin available in VST3 / AU formats, with a standalone application for testing without a DAW.

It runs on Windows and macOS and is written in C++17 using [JUCE](https://juce.com).

- **Simple Mode**: autotune intensity, key, and scale.
- **Pro Mode**: retune (0 to 400 ms), transpose (±12 semitones), mix, vocal range, scale keyboard, and real-time pitch curve.
- **7 scales**: chromatic, major, minor, harmonic minor, major pentatonic, minor pentatonic, and blues.

## Project Structure

```text
Source/
  PitchEngine.h        pitch correction engine (dependency-free, header-only)
  PluginProcessor.*    audio processing, parameters, state management
  PluginEditor.*       user interface (simple / pro modes, knobs, display)
Assets/                background image, Jul's signature (knobs + logo), audio
```

## How the Code Works

### Audio Processing Pipeline (`PluginProcessor.cpp`)

1. Input channels are mixed down to mono.
2. The `jul::PitchCorrector` engine corrects the pitch sample by sample.
3. The output blends the corrected signal with the original signal (the **Mix** parameter). The original signal is delayed by the engine's latency to keep both signals aligned.
4. The resulting signal is copied to all output channels.

One engine is used for each vocal range. All four engines are created in `prepareToPlay` so that switching between vocal ranges does not require any memory allocation during playback.

The latency (approximately 15 ms at 48 kHz) is reported to the DAW, which compensates for it automatically.

### The Engine (`PitchEngine.h`)

| Stage | Class | Description |
|---|---|---|
| Detection | `PitchDetector` | Every ~1 ms, detects the vocal period: FFT-based autocorrelation on a signal downsampled by a factor of 4, octave correction, then full-resolution refinement. |
| Note selection | `ScaleQuantizer` | Finds the closest note in the selected scale and calculates the pitch difference in semitones. |
| Smoothing | `PitchCorrector` | The pitch difference is smoothed according to the **Retune** setting: 0 ms = instant correction (robotic effect), higher values = smoother, more natural transitions. |
| Pitch shifting | `PitchCorrector::readHeads` | Three playback heads move through a circular buffer at a rate of `2^(pitch difference / 12)`. When a head drifts too far, it jumps forward by one period and crossfades with another head to avoid clicks. Audio is interpolated using an 8-point windowed sinc interpolation. |

### The User Interface (`PluginEditor.cpp`)

- `JulLookAndFeel` draws the knobs: a glowing blue arc, tick marks, and Jul's signature rotating according to the knob value.
- `PitchDisplay` displays the detected note, corrected note, pitch curve for the last 3 seconds, and scale keyboard.
- The **Intensity** knob in Simple Mode controls the same parameter as **Retune**, but in reverse (100% = 0 ms).
- The audio thread writes the detected pitch and correction values to atomic variables. The interface reads them 30 times per second.
- Turning a knob all the way up with the mouse plays the built-in audio sample.

## Building

Requirements:
- CMake 3.22 or later.
- A C++17-compatible compiler (Visual Studio 2022 on Windows, Xcode tools on macOS).

JUCE is automatically downloaded during the first configuration.

```bash
cmake -S . -B build
cmake --build build --config Release
```

The generated files can be found in `build/julengine_artefacts/Release/`:

- `VST3/`
- `Standalone/`
- `AU/` (macOS only)
