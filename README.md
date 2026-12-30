# MXB_DLSS — NVIDIA DLSS 4 Plugin for MX Bikes (OpenGL → D3D11 Interop)

> **Estado: Beta / WIP (se busca ayuda de la comunidad)**  
> Plugin nativo `.dlo` (x64) para **MX Bikes** (Beta 21+) que inyecta **NVIDIA DLSS Super Resolution / DLAA** sobre el motor OpenGL de PiBoSo, con un menú interactivo en tiempo real (**F6**).

---

## Qué funciona actualmente

- Carga nativa como plugin oficial de MX Bikes (`MXB_DLSS.dlo` en `plugins\`).
- Puente **OpenGL ↔ DirectX 11 (`WGL_NV_DX_interop2`) ↔ NVIDIA NGX DLSS** (probado con **DLSS 4 v310.9 / Transformer Preset K** en RTX 4070).
- Menú in-game (**Dear ImGui**) activado con **F6**:
  - Presets de resolución: **Off (Nativo)**, **Ultra Performance (33%)**, **Performance (50%)**, **Balanced (58%)**, **Quality (67%)**, **Ultra Quality (77%)**, **DLAA (100%)** y **Custom (33%–100%)**.
  - Selector de perfil DLSS (`Default`, `Preset A–F`, `Preset J/K Transformer`).
  - Pase de nitidez **CAS** sobre la salida de DLSS 4.
  - Escalado dinámico de FBOs internos 3D/post-procesado y restauración automática al salir a menú (`RunInit` / `RunDeinit`).
  - Captura de profundidad 3D (`fbo=65` / `fbo=17`), Halton sub-pixel jitter, vectores de movimiento de cámara con máscara para manillar/manos, y controles de calibración en vivo (`Inv MV X/Y`, `Inv JX/JY`, `Intensidad MV`, traza OpenGL de 1 frame).
  - Fallback automático **OpenGL CAS** si se compila sin el SDK de NVIDIA DLSS o sin GPU RTX.
- Configuración y logs persistentes en `Documentos\PiBoSo\MX Bikes\MXB_DLSS.ini` y `MXB_DLSS.log` (compatible con OneDrive).

---

## Qué falta pulir (¡PRs e issues bienvenidos!)

1. **Estabilidad temporal en movimiento rápido**: Actualmente los vectores de movimiento se reconstruyen solo desde cámara + profundidad (`GL_MODELVIEW_MATRIX` + `glFrustum`). En giros rápidos y sobre objetos dinámicos (ruedas, otros pilotos, suspensión) puede aparecer ghosting o desenfoque temporal.
2. **Integración más limpia con Graphics Overhaul (F5)**: Ejecutar DLSS idealmente antes del post-procesado (bloom/tonemapping) en lugar de al final del frame en `FBO 0`.
3. **Separación más consistente del HUD 2D y cursor** en todos los modos/pantallas.

---

## Instalación rápida (para probar el plugin compilado)

1. Descarga `MXB_DLSS.dlo` desde la sección **Releases** de este repositorio y cópialo en:
   ```text
   C:\Program Files (x86)\Steam\steamapps\common\MX Bikes\plugins\MXB_DLSS.dlo
   ```
2. Descarga **`nvngx_dlss.dll`** desde el repositorio oficial de [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) (`lib/Windows_x86_64/rel/nvngx_dlss.dll`) y cópialo junto a `mxbikes.exe`:
   ```text
   C:\Program Files (x86)\Steam\steamapps\common\MX Bikes\nvngx_dlss.dll
   ```
3. Asegúrate de tener instalado **Microsoft Visual C++ Redistributable (x64)** y drivers NVIDIA RTX actualizados.
4. Abre MX Bikes, entra a pista y presiona **F6**.

---

## Cómo compilar desde el código fuente

### Requisitos
- Windows 10/11 x64
- **Visual Studio 2026** (o **Visual Studio 2022** / Build Tools) con la carga de trabajo **Desktop development with C++**
- **CMake 4.2+** (para VS 2026) o **CMake 3.21+** (para VS 2022)
- **Git**
- [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) clonado en `C:\SDKs\DLSS`

### Compilación (PowerShell)

```powershell
# 1. Clonar NVIDIA DLSS SDK (solo última versión, ~250 MB)
mkdir C:\SDKs
git clone --depth 1 https://github.com/NVIDIA/DLSS.git C:\SDKs\DLSS

# 2. Configurar y compilar (Visual Studio 2026)
cmake --preset vs2026-x64-dlss
cmake --build --preset vs2026-dlss-release

# (Si usas Visual Studio 2022, usa: vs2022-x64-dlss y vs2022-dlss-release)
# (Para compilar sin NVIDIA DLSS SDK usando solo OpenGL CAS: vs2026-x64-cas y vs2026-cas-release)
```

El plugin compilado se genera en `build-dlss\Release\MXB_DLSS.dlo`.

---

## Estructura del proyecto

- `src/plugin_main.cpp` — Exportaciones nativas `.dlo` de MX Bikes (`GetModID`, `GetModDataVersion`, `GetInterfaceVersion`, `Startup`, `Shutdown`, `RunInit`, `RunDeinit`).
- `src/gl_hooks.h/.cpp` — Hooks OpenGL (`MinHook`), redirección/escalado de FBOs, extracción de profundidad 3D, Halton jitter, shader de vectores de movimiento de cámara y trazador de 1 frame.
- `src/dlss_bridge.h/.cpp` — Interoperabilidad `WGL_NV_DX_interop2` (OpenGL ↔ D3D11), inicialización/evaluación NVIDIA NGX DLSS y pase de nitidez CAS.
- `src/overlay_ui.h/.cpp` — Menú ImGui activado con **F6** y barra compacta de FPS.
- `src/config.h/.cpp` — Presets de resolución, secuencia de Halton y persistencia en `MXB_DLSS.ini`.
- `src/gl_loader.h/.cpp` & `src/logger.h/.cpp` — Cargador de extensiones OpenGL/WGL y sistema de logs.
