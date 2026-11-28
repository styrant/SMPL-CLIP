# SMPL-CLIP plugin (VST3)

JUCE 9.0.6 (git submodule at `plugin/JUCE`), CMake, VST3 only. The DSP and interface are
ported from the HTML prototype in `design/views.html`.

## Layout

| Path | What |
|---|---|
| `Source/Params.h` | parameter IDs, ranges and defaults |
| `Source/Engine.*` | DSP: drive, tone EQ, oversampled clipper, multiband, M/S, ceiling safety, delta, level-matched bypass |
| `Source/Analysis.h` | lock-free metering hand-off from the audio thread to the editor |
| `Source/Model.h`, `Views.*`, `Widgets.h`, `Theme.h` | LVL / WAVE / CURVE views, meters, spectrum + tone strip, knobs and controls |
| `Source/PluginEditor.*` | editor: tabs, settings panel, presets, A/B, undo, window size, OpenGL |
| `Tests/EngineTests.cpp` | offline DSP tests (transparency, ceiling, aliasing, delta, bypass, tone) |
| `Tests/HostCheck.cpp` | minimal VST3 host: loads the built plugin, processes audio, checks state and opens the editor |

## Build

```bash
git submodule update --init --recursive
```

Linux needs:

```bash
sudo apt-get install -y build-essential cmake ninja-build pkg-config libasound2-dev libfreetype-dev libfontconfig1-dev libx11-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev
```

```bash
cmake -S plugin -B plugin/build -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build plugin/build --config Release --target SMPLCLIP_VST3 SMPLCLIP_Tests
```

The plugin is written to `plugin/build/SMPLCLIP_artefacts/Release/VST3/SMPL-CLIP.vst3`.
Copy it to your VST3 folder:

- Windows: `C:\Program Files\Common Files\VST3`
- macOS: `~/Library/Audio/Plug-Ins/VST3`
- Linux: `~/.vst3`

GitHub Actions (`.github/workflows/build-vst3.yml`) builds Windows, macOS (universal) and Linux
on every push that touches `plugin/`, runs the DSP tests, and uploads each VST3 as an artifact.
The macOS build is not code-signed or notarized.
