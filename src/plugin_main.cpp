#include "config.h"
#include "gl_hooks.h"
#include "logger.h"

#include <Windows.h>
#include <atomic>
#include <string>

namespace {

HMODULE g_moduleHandle = nullptr;
std::wstring g_dataDir;
std::atomic<bool> g_started{false};

std::wstring ResolveWritableDataDir() {
    // Pure kernel32 implementation (safe even inside DllMain loader lock).
    // Prefer an existing PiBoSo\MX Bikes folder under OneDrive (ES/EN) or USERPROFILE.
    auto dirExists = [](const std::wstring& path) -> bool {
        DWORD attrs = GetFileAttributesW(path.c_str());
        return (attrs != INVALID_FILE_ATTRIBUTES) && ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0);
    };

    wchar_t oneDriveBuf[MAX_PATH]{};
    DWORD odLen = GetEnvironmentVariableW(L"OneDrive", oneDriveBuf, MAX_PATH);
    if (odLen > 0 && odLen < MAX_PATH) {
        std::wstring od(oneDriveBuf, odLen);
        const std::wstring candidates[] = {
            od + L"\\Documentos\\PiBoSo\\MX Bikes",
            od + L"\\Documents\\PiBoSo\\MX Bikes"
        };
        for (const auto& c : candidates) {
            if (dirExists(c)) {
                return c;
            }
        }
    }

    wchar_t profileBuf[MAX_PATH]{};
    DWORD len = GetEnvironmentVariableW(L"USERPROFILE", profileBuf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::wstring prof(profileBuf, len);
        const std::wstring candidates[] = {
            prof + L"\\OneDrive\\Documentos\\PiBoSo\\MX Bikes",
            prof + L"\\OneDrive\\Documents\\PiBoSo\\MX Bikes",
            prof + L"\\Documentos\\PiBoSo\\MX Bikes",
            prof + L"\\Documents\\PiBoSo\\MX Bikes"
        };
        for (const auto& c : candidates) {
            if (dirExists(c)) {
                return c;
            }
        }

        std::wstring docs = prof + L"\\Documents";
        std::wstring piboso = docs + L"\\PiBoSo";
        std::wstring mxb = piboso + L"\\MX Bikes";
        CreateDirectoryW(docs.c_str(), nullptr);
        CreateDirectoryW(piboso.c_str(), nullptr);
        CreateDirectoryW(mxb.c_str(), nullptr);
        if (dirExists(mxb)) {
            return mxb;
        }
    }

    // Fallback: user TEMP directory
    wchar_t tempBuf[MAX_PATH]{};
    len = GetTempPathW(MAX_PATH, tempBuf);
    if (len > 0 && len < MAX_PATH) {
        std::wstring dir = std::wstring(tempBuf, len) + L"MXB_DLSS";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return L".";
}

void EnsureInitializedLoggingAndConfig() {
    static std::atomic<bool> initialized{false};
    bool expected = false;
    if (!initialized.compare_exchange_strong(expected, true)) {
        return;
    }

    g_dataDir = ResolveWritableDataDir();
    mxb_dlss::Logger::Init(g_dataDir + L"\\MXB_DLSS.log");
    mxb_dlss::ConfigManager::Get().SetIniPath(g_dataDir + L"\\MXB_DLSS.ini");
    mxb_dlss::ConfigManager::Get().Load();
    mxb_dlss::Logger::Info("MXB_DLSS initialized. Data dir ready.");
}

void StartPluginRuntime() {
    bool expected = false;
    if (!g_started.compare_exchange_strong(expected, true)) {
        return;
    }

    EnsureInitializedLoggingAndConfig();
    mxb_dlss::Logger::Info("MXB_DLSS Startup() installing OpenGL hooks...");
    mxb_dlss::GlHooks::Get().Install(g_dataDir);
}

void StopPluginRuntime() {
    bool expected = true;
    if (!g_started.compare_exchange_strong(expected, false)) {
        return;
    }

    mxb_dlss::Logger::Info("MXB_DLSS shutting down...");
    mxb_dlss::ConfigManager::Get().Save();
    mxb_dlss::GlHooks::Get().Uninstall();
    mxb_dlss::Logger::Shutdown();
}

} // namespace

// -----------------------------------------------------------------------------
// PiBoSo MX Bikes Output Plugin (.dlo) Exports
// -----------------------------------------------------------------------------
extern "C" {

__declspec(dllexport) char* GetModID() {
    EnsureInitializedLoggingAndConfig();
    mxb_dlss::Logger::Info("Export GetModID() called -> \"mxbikes\"");
    return const_cast<char*>("mxbikes");
}

__declspec(dllexport) int GetModDataVersion() {
    EnsureInitializedLoggingAndConfig();
    const int ver = mxb_dlss::ConfigManager::Get().Config().modDataVersion;
    mxb_dlss::Logger::Info("Export GetModDataVersion() called -> %d", ver);
    return ver;
}

__declspec(dllexport) int GetInterfaceVersion() {
    EnsureInitializedLoggingAndConfig();
    const int ver = mxb_dlss::ConfigManager::Get().Config().interfaceVersion;
    mxb_dlss::Logger::Info("Export GetInterfaceVersion() called -> %d", ver);
    return ver;
}

__declspec(dllexport) int Startup(char* _szSavePath) {
    EnsureInitializedLoggingAndConfig();
    mxb_dlss::Logger::Info("Export Startup(savePath=%s) called", _szSavePath ? _szSavePath : "(null)");
    StartPluginRuntime();
    return 0; // 0 = 100Hz OK, -1 = disable plugin
}

__declspec(dllexport) void Shutdown() {
    mxb_dlss::Logger::Info("Export Shutdown() called");
    StopPluginRuntime();
}

__declspec(dllexport) void RunInit(void* _pData, int _iDataSize) {
    (void)_pData;
    (void)_iDataSize;
    mxb_dlss::Logger::Info("Export RunInit() -> entered track");
    mxb_dlss::GlHooks::Get().SetOnTrack(true);
}

__declspec(dllexport) void RunDeinit() {
    mxb_dlss::Logger::Info("Export RunDeinit() -> left track");
    mxb_dlss::GlHooks::Get().SetOnTrack(false);
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpReserved) {
    (void)lpReserved;
    switch (fdwReason) {
        case DLL_PROCESS_ATTACH:
            g_moduleHandle = hinstDLL;
            DisableThreadLibraryCalls(hinstDLL);
            EnsureInitializedLoggingAndConfig();
            mxb_dlss::Logger::Info("DllMain(DLL_PROCESS_ATTACH) - MXB_DLSS.dlo loaded into process");
            break;
        case DLL_PROCESS_DETACH:
            mxb_dlss::Logger::Info("DllMain(DLL_PROCESS_DETACH)");
            StopPluginRuntime();
            break;
        default:
            break;
    }
    return TRUE;
}
