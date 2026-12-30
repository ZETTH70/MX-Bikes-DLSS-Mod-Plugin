cmake_minimum_required(VERSION 3.21)
project(MXB_DLSS_Plugin LANGUAGES CXX C)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "MX Bikes plugins (.dlo) must be built for Windows x64.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# ------------------------------------------------------------------------------
# Optional NVIDIA DLSS SDK path
# Clone https://github.com/NVIDIA/DLSS (or download NVIDIA NGX SDK) and pass:
#   -DDLSS_SDK_DIR="C:/path/to/DLSS"
# ------------------------------------------------------------------------------
set(DLSS_SDK_DIR "" CACHE PATH "Path to NVIDIA DLSS SDK root (containing include/ and lib/)")

set(MXB_HAS_NGX_SDK OFF)
if(DLSS_SDK_DIR)
    find_path(NGX_INCLUDE_DIR
        NAMES nvsdk_ngx.h
        HINTS "${DLSS_SDK_DIR}/include"
    )
    find_library(NGX_LIBRARY_RELEASE
        NAMES nvsdk_ngx_d
        HINTS
            "${DLSS_SDK_DIR}/lib/Windows_x86_64/x64"
            "${DLSS_SDK_DIR}/lib/x64"
    )
    find_library(NGX_LIBRARY_DEBUG
        NAMES nvsdk_ngx_d_dbg nvsdk_ngx_d
        HINTS
            "${DLSS_SDK_DIR}/lib/Windows_x86_64/x64"
            "${DLSS_SDK_DIR}/lib/x64"
    )

    if(NGX_INCLUDE_DIR AND NGX_LIBRARY_RELEASE)
        set(MXB_HAS_NGX_SDK ON)
        message(STATUS "NVIDIA NGX / DLSS SDK found: ${NGX_INCLUDE_DIR}")
    else()
        message(WARNING "DLSS_SDK_DIR was set (${DLSS_SDK_DIR}), but nvsdk_ngx.h or nvsdk_ngx_d.lib was not found. Building with OpenGL CAS fallback only.")
    endif()
else()
    message(STATUS "DLSS_SDK_DIR not set. Building with OpenGL CAS/Bilinear upscaler fallback. Pass -DDLSS_SDK_DIR=... to enable hardware NVIDIA NGX DLSS.")
endif()

# ------------------------------------------------------------------------------
# Dependencies via FetchContent: MinHook & Dear ImGui
# ------------------------------------------------------------------------------
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG        v1.3.3
)
FetchContent_MakeAvailable(minhook)

add_library(minhook_mxb STATIC
    "${minhook_SOURCE_DIR}/src/buffer.c"
    "${minhook_SOURCE_DIR}/src/hook.c"
    "${minhook_SOURCE_DIR}/src/trampoline.c"
    "${minhook_SOURCE_DIR}/src/hde/hde64.c"
)
target_include_directories(minhook_mxb PUBLIC
    "${minhook_SOURCE_DIR}/include"
)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.91.6
)
FetchContent_MakeAvailable(imgui)

add_library(imgui_mxb STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp"
)
target_include_directories(imgui_mxb PUBLIC
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends"
)

# ------------------------------------------------------------------------------
# MXB_DLSS Output Plugin (.dlo)
# ------------------------------------------------------------------------------
add_library(MXB_DLSS SHARED
    src/plugin_main.cpp
    src/config.h
    src/config.cpp
    src/logger.h
    src/logger.cpp
    src/gl_loader.h
    src/gl_loader.cpp
    src/dlss_bridge.h
    src/dlss_bridge.cpp
    src/gl_hooks.h
    src/gl_hooks.cpp
    src/overlay_ui.h
    src/overlay_ui.cpp
)

target_include_directories(MXB_DLSS PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(MXB_DLSS PRIVATE
    minhook_mxb
    imgui_mxb
    opengl32
    d3d11
    dxgi
)

if(MXB_HAS_NGX_SDK)
    target_compile_definitions(MXB_DLSS PRIVATE MXB_HAS_NGX_SDK=1)
    target_include_directories(MXB_DLSS PRIVATE "${NGX_INCLUDE_DIR}")
    target_link_libraries(MXB_DLSS PRIVATE
        $<$<CONFIG:Debug>:${NGX_LIBRARY_DEBUG}>
        $<$<NOT:$<CONFIG:Debug>>:${NGX_LIBRARY_RELEASE}>
    )
else()
    target_compile_definitions(MXB_DLSS PRIVATE MXB_HAS_NGX_SDK=0)
endif()

# PiBoSo MX Bikes expects 64-bit output plugins with the .dlo extension.
set_target_properties(MXB_DLSS PROPERTIES
    PREFIX ""
    OUTPUT_NAME "MXB_DLSS"
    SUFFIX ".dlo"
)

target_compile_definitions(MXB_DLSS PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
)

if(MSVC)
    target_compile_options(MXB_DLSS PRIVATE /W4 /MP)
endif()
