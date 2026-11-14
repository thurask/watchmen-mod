# Third-party notices

The add-on compiles against two header-only dependencies, kept as git submodules at pinned commits. Their files are not
modified; `build.sh` refuses to build when any of the 12 files listed in `third_party/SOURCES.sha256` differs.

| Submodule | Upstream | Pinned commit | Files used | Licence |
|---|---|---|---|---|
| `third_party/reshade` | https://github.com/crosire/reshade, tag `v6.8.0` | `18deaa52de0c425a78b329e9cb3c497281cd00ec` | `include/reshade*.hpp` (8 files): the ReShade add-on API, version 20 | BSD-3-Clause OR MIT (SPDX line in each header); `LICENSE.md` in the submodule (BSD-3-Clause, Copyright 2014 Patrick Mours) |
| `third_party/imgui` | https://github.com/ocornut/imgui, tag `v1.92.5-docking` | `3912b3d9a9c1b3f17431aebafd86d2f40ee6e59c` | `imgui.h`, `imconfig.h` | MIT, `LICENSE.txt` in the submodule (Copyright (c) 2014-2025 Omar Cornut) |

`reshade/include/reshade_overlay.hpp` also carries Omar Cornut's copyright for the Dear ImGui declarations it repeats.

The add-on binary contains no code from either project beyond what these headers declare inline: the Dear ImGui functions
it calls are reached through the function table ReShade passes at run time, and ReShade itself is not shipped.
