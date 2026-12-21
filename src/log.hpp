#pragma once
#include <windows.h>

namespace cvap::log {

// Opens (truncates) a log file next to the given module.
void open(HMODULE beside, const wchar_t* file_name);

// printf-style, one line per call, timestamped; safe from any thread.
void info(const char* format, ...);

}  // namespace cvap::log
