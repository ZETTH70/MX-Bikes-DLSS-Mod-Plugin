#pragma once

#include <string>

namespace mxb_dlss {

class Logger {
public:
    static void Init(const std::wstring& logFilePath);
    static void Shutdown();
    static void Info(const char* fmt, ...);
    static void Warn(const char* fmt, ...);
    static void Error(const char* fmt, ...);
};

} // namespace mxb_dlss
