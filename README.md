# MXB_DLSS — NVIDIA DLSS 4 Plugin for MX Bikes (OpenGL → D3D11 Interop)

> **Status: Beta / WIP (Community contributions welcome!)**  
> Native 64-bit `.dlo` output plugin for **MX Bikes** (Beta 21+) that brings **NVIDIA DLSS Super Resolution / DLAA** to PiBoSo's OpenGL engine, complete with a real-time in-game menu (**F6**).

---

## What Currently Works

- Native MX Bikes plugin loading (`MXB_DLSS.dlo` inside `plugins\`).
- **OpenGL ↔ DirectX 11 (`WGL_NV_DX_interop2`) ↔ NVIDIA NGX DLSS** VRAM bridge (tested with **DLSS 4 v310.9 / Transformer Preset K** on an RTX 4070).
- In-game **Dear ImGui** overlay toggled with **F6**:
  - Resolution presets: **Off (Native)**, **Ultra Performance (33%)**, **Performance (50%)**, **Balanced (58%)**, **Quality (67%)**, **Ultra Quality (77%)**, **DLAA (100%)**, and **Custom (33%–100%)**.
  - DLSS render profile selector (`Default`, `Preset A–F`, `Preset J/K Transformer`).
  - Post-DLSS **CAS** sharpening pass (since DLSS 4 deprecated built-in `InSharpness`).
  - Dynamic scaling of fullscreen internal 3D/post-process FBOs (`fbo=65`, `fbo=17`, etc.) with automatic restoration when switching back to `Off` or leaving the track (`RunInit` / `RunDeinit`).
  - 3D depth extraction (including MSAA depth resolve), Halton sub-pixel projection jitter, depth-reconstructed camera motion vectors with a first-person handlebar/hands depth mask, live calibration toggles (`Inv MV X/Y`, `Inv JX/JY`, `MV Intensity`), and a 1-frame OpenGL pipeline tracer.
  - Automatic **OpenGL CAS** fallback upscaler when built without the NVIDIA DLSS SDK or running on non-RTX GPUs.
- Persistent config & logs saved in `Documents\PiBoSo\MX Bikes\MXB_DLSS.ini` and `MXB_DLSS.log` (OneDrive-aware).

---

## Known Issues / Help Wanted (PRs & Issues Welcome!)

1. **Temporal stability during fast motion**: Motion vectors are currently reconstructed from camera matrices + depth only (`GL_MODELVIEW_MATRIX` + `glFrustum`). Fast camera turns and dynamic objects (wheels, suspension, other riders) can show temporal smearing or ghosting.
2. **Cleaner integration with Graphics Overhaul (F5)**: Ideally DLSS should run *before* Graphics Overhaul's post-processing chain (bloom/tonemapping) instead of at the end of the frame on `FBO 0`.
3. **More consistent 2D HUD / cursor separation** across all screens and resolutions.

---

## Quick Installation (Pre-built Release)

1. Download `MXB_DLSS.dlo` from the **Releases** page and place it in:
   ```text
   C:\Program Files (x86)\Steam\steamapps\common\MX Bikes\plugins\MXB_DLSS.dlo
   ```
2. Download **`nvngx_dlss.dll`** from the official [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) (`lib/Windows_x86_64/rel/nvngx_dlss.dll`) and place it next to `mxbikes.exe`:
   ```text
   C:\Program Files (x86)\Steam\steamapps\common\MX Bikes\nvngx_dlss.dll
   ```
3. Make sure you have an **NVIDIA RTX GPU**, up-to-date drivers, and **Microsoft Visual C++ Redistributable (x64)** installed.
4. Launch MX Bikes, load onto a track, and press **F6**.

---

## Building from Source

### Requirements
- Windows 10/11 (x64)
- **Visual Studio 2026** (or **Visual Studio 2022** / Build Tools) with the **Desktop development with C++** workload
- **CMake 4.2+** (for VS 2026) or **CMake 3.21+** (for VS 2022)
- **Git**
- [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) cloned to `C:\SDKs\DLSS`

### Build Steps (PowerShell)

```powershell
# 1. Shallow-clone NVIDIA DLSS SDK (~250 MB)
mkdir C:\SDKs
git clone --depth 1 https://github.com/NVIDIA/DLSS.git C:\SDKs\DLSS

# 2. Configure and build (Visual Studio 2026)
cmake --preset vs2026-x64-dlss
cmake --build --preset vs2026-dlss-release

# (For Visual Studio 2022, use: vs2022-x64-dlss and vs2022-dlss-release)
# (To build without the NVIDIA DLSS SDK using OpenGL CAS fallback: vs2026-x64-cas and vs2026-cas-release)
```

The compiled plugin will be output to `build-dlss\Release\MXB_DLSS.dlo`.

---

## Project Structure

- `src/plugin_main.cpp` — Native MX Bikes `.dlo` exports (`GetModID`, `GetModDataVersion`, `GetInterfaceVersion`, `Startup`, `Shutdown`, `RunInit`, `RunDeinit`).
- `src/gl_hooks.h/.cpp` — OpenGL hooks (`MinHook`), FBO redirection & dynamic fullscreen FBO scaling, 3D depth extraction, Halton jitter, camera motion vector GLSL pass, and 1-frame pipeline tracer.
- `src/dlss_bridge.h/.cpp` — `WGL_NV_DX_interop2` (OpenGL ↔ D3D11) bridge, NVIDIA NGX DLSS initialization/evaluation, and post-DLSS CAS sharpening pass.
- `src/overlay_ui.h/.cpp` — F6 Dear ImGui configuration menu and compact FPS HUD.
- `src/config.h/.cpp` — DLSS presets, Halton sequence, and `MXB_DLSS.ini` persistence.
- `src/gl_loader.h/.cpp` & `src/logger.h/.cpp` — OpenGL/WGL extension loader and file logger.
