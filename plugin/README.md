# SMPL-CLIP plugin

JUCE 9.0.6 (git submodule at `plugin/JUCE`) with a CMake project that targets VST3.
The sources in `Source/` are placeholders until the DSP and GUI are ported from
`design/views.html`.

## Get the code

```bash
git submodule update --init --recursive
```

## Linux build dependencies

```bash
sudo apt-get install -y build-essential cmake ninja-build pkg-config libasound2-dev libfreetype-dev libfontconfig1-dev libx11-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libgl1-mesa-dev
```

## Build (not run yet)

```bash
cmake -S plugin -B plugin/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build plugin/build --target SMPLCLIP_VST3
```
