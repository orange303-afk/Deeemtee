# Deeemtee

A synthetic speech & vocal instrument plugin (**VST3 / AU / Standalone**) for **Windows** and **macOS Universal** (`arm64` + `x86_64`). Built around classic MacinTalk-style voices, a built-in Piano Roll, a live **MIDI Script Mode**, and a **WORLD + Signalsmith Stretch** vocal resynthesis engine inspired by *Divine Moments of Truth*.

<img width="1572" height="968" alt="image" src="https://github.com/user-attachments/assets/4f3db774-656e-421e-95fd-4186033eb5f3" />


## Features

- **Two Input Modes:**
  - **Piano Roll Mode:** Create, drag, resize, transpose, and type phrases or hyphen-linked syllables (`di-`, `vi-`, `ne`) directly onto notes synchronized to the DAW transport. Supports `.mid` drag-and-drop import and live **REC MIDI** capture.
  - **MIDI Script Mode (`MIDI` button):** Switches the screen to a retro CRT text editor with a blinking `_` cursor (one line = one phrase). Incoming MIDI notes or chords from a keyboard or external DAW Piano Roll trigger lines in sequence, pitched to the played notes with gate/sustain control (`CHOP`, `FIT`, `SPEECH`).
- **Synthesis Engines (`AUTO`, `WORLD`, `POLY`, `SMPL`):**
  - **WORLD Vocoder:** Pitch-locked resynthesis (`FORCE NOTE`) or natural melody (`NATURAL`), formant shifting, formant-to-pitch link, delayed vibrato, robotize, and legato pitch glide.
  - **Signalsmith Stretch:** Phase-locked polyphonic/FX pitch & time stretching for polyphonic voices and real-time MIDI Script playback.
  - **Sampler Varispeed:** Classic zero-latency varispeed resampling.
- **Speech Modes (`SPEECH`, `FIT`, `CHOP`):**
  - `SPEECH` — plays each phrase at its natural length (one-shot in MIDI Script mode).
  - `FIT` — vowel-aware stretching to match note duration (or sustains the steady vowel while held in MIDI Script mode).
  - `CHOP` — gates/chops cleanly at note off.
- **Speech Engines:**
  - **Windows:** SAPI 5 (`SapiEngine`) — works with any installed SAPI 5 voices, including classic MacinTalk voices via the separate **WinTalker SAPI5** installer (Bad News, Good News, Cellos, Pipe Organ, Bells, Zarvox, Trinoids, etc.).
  - **macOS:** Native `say` / MacinTalk speech synthesis (`MacSpeechEngine`).
- **Vocal Polish & Presets:** Built-in EQ, warmth saturation, stereo doubler (`WIDTH`), and `.dmtpreset` preset management.
- **Real-time Safe:** All TTS and resynthesis run on a background worker thread (`RenderManager`) with a 2-level cache; `processBlock` never allocates or blocks.

## Installation

> [!IMPORTANT]
> **Windows users — Classic MacinTalk Voices (`Bad News`, `Good News`, `Cellos`, `Zarvox`, `Pipe Organ`, etc.):**
> Deeemtee does **not** bundle these voices. On **macOS**, they are built into the OS (`say`). On **Windows**, the plugin works out of the box with any system SAPI 5 voice, but to get the classic MacinTalk voices you need to install **WinTalker SAPI5 (x64)** separately (requires Administrator privileges):
> **[Download WinTalkerSAPI5.zip (DataJake TTS Archive)](https://datajake.braillescreen.net/TTS/SAPI/Various/Engines/WinTalkerSAPI5.zip)** — extract and run `WinTalkerSAPI5X64.exe`, then restart your DAW.

Pre-built binaries are available on the [Releases](https://github.com/orange303-afk/Deeemtee/releases) page:

- **macOS Universal (`Deeemtee-<version>-macOS-Universal.pkg`):** Installs `Deeemtee.vst3` (`/Library/Audio/Plug-Ins/VST3`), `Deeemtee.component` (`/Library/Audio/Plug-Ins/Components`), and `Deeemtee.app` (`/Applications`). Includes a `postinstall` script that automatically clears `com.apple.quarantine` attributes from the freshly installed bundles and refreshes `AudioComponentRegistrar`.
  *(If macOS Gatekeeper warns when opening an unsigned `.pkg` downloaded from the internet, right-click the `.pkg` → **Open**, or allow it in **System Settings → Privacy & Security**.)*
- **Windows x64 (`Deeemtee-<version>-Windows-x64.zip`):** Contains `Deeemtee.vst3` (copy to `C:\Program Files\Common Files\VST3`) and `Deeemtee.exe` (Standalone).

## Building from Source

Requires CMake 3.22+, C++20 compiler (Visual Studio 2022/2026 on Windows or Xcode on macOS), and external dependencies in `external/`:

```bash
mkdir -p external
git clone --depth 1 --branch 8.0.15 https://github.com/juce-framework/JUCE.git external/JUCE
git clone https://github.com/mmorise/World.git external/World && git -C external/World checkout c794856
git clone https://github.com/Signalsmith-Audio/signalsmith-stretch.git external/signalsmith-stretch && git -C external/signalsmith-stretch checkout 88061fd
git clone --depth 1 --branch 0.6.6 https://github.com/Signalsmith-Audio/linear.git external/signalsmith-linear
```

### Windows (x64)

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --target Deeemtee_VST3 Deeemtee_Standalone dmt_render_test
```

Run the headless verification suite:

```powershell
build\dmt_render_test_artefacts\Release\dmt_render_test.exe demos
```

### macOS (Universal `arm64` + `x86_64`)

```bash
cmake -S . -B build-mac -DCMAKE_BUILD_TYPE=Release -DDEEEMTEE_UNIVERSAL=ON
cmake --build build-mac --config Release --parallel --target Deeemtee_VST3 Deeemtee_AU Deeemtee_Standalone
./tools/macos/build_pkg.sh build-mac dist 0.2.0
```

## Architecture

- `src/dmt/PartModel.*` — Piano Roll note model with undo/redo and immutable `PartSnapshot`s.
- `src/dmt/RenderManager.*` — Background worker thread, 2-level cache (TTS/WORLD analysis + synthesized clips), and epoch-safe atomic `PlaybackPlan` publishing.
- `src/dmt/VocalSynth.*` — WORLD vocoder, Signalsmith Stretch, and Sampler Varispeed synthesis + vowel-aware time mapping and syllable boundary detection.
- `src/dmt/PluginProcessor.*` — Lock-free DAW transport scheduler, real-time MIDI Script polyphonic voice pool, and `EffectsRack`.
- `src/dmt/PluginEditor.*`, `PianoRoll.*`, `MidiTextEditor.*`, `HardwareLookAndFeel.*` — Hardware-styled UI, Piano Roll, and CRT MIDI Script editor.
- `src/dmt/SpeechEngine.h`, `SapiEngine.*`, `MacSpeechEngine.*`, `ToneEngine.*` — Platform TTS backends.
