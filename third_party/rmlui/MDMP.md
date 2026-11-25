# RmlUi 6.3 in MDMP

- Source: `https://github.com/mikke89/RmlUi`, tag `6.3`, commit `ba95ffe8bfb6370efb2cdcca927eaad4710c5413`.
- MIT (`LICENSE.txt`). Parts with their own licences: `Include/RmlUi/Core/Containers/LICENSE.txt` (robin_hood, itlib),
  `Backends/RmlUi_DirectX/LICENSE.txt` (D3D12 Memory Allocator, OffsetAllocator).
- Changed after that: `Backends/RmlUi_Renderer_DX12.h` and `.cpp` got a **host mode** (every change marked `MDMP:`):
  a constructor that draws with somebody else's device and queue, into textures of its own cleared to transparent, without
  a swapchain and without presenting; `Get_HostOutput()` and `Set_HostQueue()`. With a window it works as before. No
  other file is changed. Every file's git blob checksum was compared with the release's commit before it was added here.
  499 files came from an earlier copy of the same release on this computer, three were downloaded from the commit:
  `RmlUi_Renderer_DX12.cpp` (377 205 B, blob `365ef3d5810e12da55aa4f5bd05f70033589ccc6`),
  `RmlUi_Renderer_DX12.h` (29 366 B, `da7579039610251317d613665c60db2f49450d1a`),
  `RmlUi_Backend_Win32_DX12.cpp` (13 197 B, `41ecbfd40c33770a658475fcd602436d7948d087`).
- Kept: `LICENSE.txt`, `Include/`, `Source/Core/`, `Source/Debugger/`, and of `Backends/` the DirectX 12 renderer with
  `RmlUi_DirectX/`, the Win32 platform and the headers they include. Left out: RmlUi's own build files (the targets are
  in the project's `CMakeLists.txt`), samples, tests, other renderers, the Lua, Lottie and SVG plugins.
- Built: `Source/Core` with the FreeType font engine, static (`mdmp_rmlui`); the DirectX 12 renderer and the Win32
  platform (`mdmp_rmlui_dx12`; the renderer's `.cpp` includes the two libraries in `RmlUi_DirectX/` itself).
  `Source/Debugger/` and `RmlUi_Backend_Win32_DX12.cpp` (the sample's window loop) are not built.
- Client only. The server has no part of it.
