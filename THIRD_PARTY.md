# Third-party software

Mostly Harmless Engine is under the MIT License (`LICENSE`). It uses the libraries below, each
under its own license. Their license texts are in `licenses/`.

## In the engine and in every game made with it

| Library | Version | License | How it is used | License text |
| --- | --- | --- | --- | --- |
| [SDL](https://github.com/libsdl-org/SDL) | 2.32.8 | zlib | Window, input and gamepads. A separate library (`SDL2.dll`). | `licenses/SDL2.txt` |
| [OpenAL Soft](https://github.com/kcat/openal-soft) | 1.24.3 | LGPL 2.0 or later | Audio on the desktop. A separate library (`OpenAL32.dll`). | `licenses/OpenAL-Soft.txt`, `licenses/OpenAL-Soft-pffft.txt` |
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | 5.6.0 | MIT | Physics. Linked into the engine. | `licenses/JoltPhysics.txt` |
| [Recast and Detour](https://github.com/recastnavigation/recastnavigation) | 1.6.0 | zlib | Navigation mesh. Linked into the engine. | `licenses/Recast.txt` |
| [FreeType](https://github.com/freetype/freetype) | 2.13.3 | FreeType License (FTL) | Font rasterizing. Linked into the engine. | `licenses/FreeType.txt`, `licenses/FreeType-FTL.txt` |
| [HarfBuzz](https://github.com/harfbuzz/harfbuzz) | 10.4.0 | MIT ("Old MIT") | Text shaping. Linked into the engine. | `licenses/HarfBuzz.txt` |
| [JSON for Modern C++](https://github.com/nlohmann/json) | 3.11.3 | MIT | Reading and writing JSON. Header only. | `licenses/nlohmann-json.txt` |
| [Dawn](https://github.com/google/dawn) | release v20261016.190333 | BSD 3-Clause | The WebGPU renderer on the desktop (`MostlyHarmlessWebGpu`). | `licenses/Dawn.txt` |
| [glad](https://github.com/Dav1dde/glad) | generated loader | (WTFPL or CC0) and Apache 2.0; `khrplatform.h` MIT | OpenGL loader. | `licenses/glad.txt`, `licenses/khrplatform.txt` |
| [stb](https://github.com/nothings/stb) (`stb_image`, `stb_image_write`, `stb_perlin`, `stb_vorbis`) | | MIT or public domain | Images, noise and `.ogg`. | `licenses/stb.txt` |
| [dr_wav](https://github.com/mackron/dr_libs) | | Public domain or MIT No Attribution | `.wav` decoding. | `licenses/dr_wav.txt` |
| [pl_mpeg](https://github.com/phoboslab/pl_mpeg) | | MIT | MPEG-1 video. | `licenses/pl_mpeg.txt` |
| [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | | MIT | Memory for the Vulkan renderer. | `licenses/VulkanMemoryAllocator.txt` |
| DejaVu Sans | 2.37 | Bitstream Vera Fonts license, with the DejaVu changes in the public domain | The font of the pause menu, copied into each project. | `licenses/DejaVuSans.txt` |

On Windows the WebGPU renderer also loads `dxcompiler.dll`, `dxil.dll` and `d3dcompiler_47.dll`.
They come from the Windows SDK of the machine that built the engine and are redistributed under
that SDK's license terms.

A game built for the browser is compiled with [Emscripten](https://github.com/emscripten-core/emscripten)
and carries its runtime (MIT, or the University of Illinois/NCSA license).

## In the editor only

| Library | Version | License | How it is used | License text |
| --- | --- | --- | --- | --- |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.91.8 (docking) | MIT | The editor's interface. | `licenses/DearImGui.txt` |
| [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo) | master | MIT | The move, rotate and scale handles. | `licenses/ImGuizmo.txt` |
| [Assimp](https://github.com/assimp/assimp) | 5.4.3 | BSD 3-Clause | Importing models. | `licenses/Assimp.txt` |

## What this asks of a game

- **Notices.** The MIT, BSD, zlib and FreeType licenses ask that their copyright notice and
  license text go with a program that contains the library. Build Game puts this file and the
  `licenses/` folder in every package, Windows, Linux, macOS and web; keep them there. The
  FreeType License also asks for a line in the game's documentation or credits that says the
  software is based in part on the work of the FreeType Team.
- **OpenAL Soft (LGPL).** The engine does not link OpenAL Soft into itself: it loads it as a
  separate library, which a player can replace with another build of OpenAL Soft. A game has to
  keep it that way, ship the license text (a package from Build Game carries
  `LICENSE-OpenAL-Soft.txt` beside the library) and say where the library's source is:
  https://github.com/kcat/openal-soft, tag `1.24.3`. A change to OpenAL Soft itself has to be
  published under the LGPL.
- **DejaVu Sans.** A project that keeps the font ships `DejaVuSans.LICENSE.txt` beside it; Build
  Game copies it.

This file describes the licenses; it is not legal advice.
