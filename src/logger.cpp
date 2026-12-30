#include "logger.h"

#include <Windows.h>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace mxb_dlss {

namespace {
std::mutex g_logMutex;
FILE* g_logFile = nullptr;

void WriteLog(const char* level, const char* fmt, va_list args) {
    std::lock_guard<std::mutex> lock(g_logMutex);

    SYSTEMTIME st{};
    GetLocalTime(&st);

    char msgBuf[2048]{};
    vsnprintf(msgBuf, sizeof(msgBuf), fmt, args);

    char lineBuf[2200]{};
    snprintf(lineBuf, sizeof(lineBuf), "[%02u:%02u:%02u.%03u][%s] %s\n",
             st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, level, msgBuf);

    OutputDebugStringA(lineBuf);
    if (g_logFile) {
        fputs(lineBuf, g_logFile);
        fflush(g_logFile);
    }
}
} // namespace

void Logger::Init(const std::wstring& logFilePath) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) {
        fclose(g_logFile);
        g_logFile = nullptr;
    }
    _wfopen_s(&g_logFile, logFilePath.c_str(), L"w");
}

void Logger::Shutdown() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) {
        fclose(g_logFile);
        g_logFile = nullptr;
    }
}

void Logger::Info(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog("INFO", fmt, args);
    va_end(args);
}

void Logger::Warn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog("WARN", fmt, args);
    va_end(args);
}

void Logger::Error(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLog("ERROR", fmt, args);
    va_end(args);
}

} // namespace mxb_dlss
