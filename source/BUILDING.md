# Building

This is LunaKit from [StarlessCatDev/smo-lunakit](https://github.com/StarlessCatDev/smo-lunakit), commit `4eeeb126da02aa3ca93bf4f7b523c35afd99ff69`, with these changes (December 2026):

- new: `src/studio`, `include/studio` (all of TAS Studio)
- changed: `src/main.cpp`, `src/smo-tas/STAS.cpp`, `src/ghost/GhostManager.cpp`, `src/helpers/fsHelper.cpp`, some files in `src/devgui`, their headers, `include/Imgui.hpp`, and the symbol lists `syms/main.sym`, `syms/nn/hid.sym`, `syms/nn/os.sym`
- left out, because the build does not need them: LunaKit's font, test stages, art and `devworlds`

You need CMake, Ninja, Clang and LLD 19, and Python 3.11 or newer with `pyelftools`, `mmh3` and `lz4`.

```
git clone --recursive https://github.com/fartchicken579/smo-tas-studio
cd smo-tas-studio/source
python sys/tools/setup_libcxx_prepackaged.py
python sys/tools/setup_sail.py
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

On Windows, first run `git apply ../patches/hakkun-windows.patch` inside `sys`, and build from a path without spaces.

The result is `build/smo-lunakit.nso`. It belongs into the mod as `exefs/subsdk4`, beside `build/main.npdm`.
