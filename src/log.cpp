#include "log.hpp"

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <share.h>

namespace cvap::log {
namespace {

std::mutex mutex;
FILE* file = nullptr;

}  // namespace

void open(HMODULE beside, const wchar_t* file_name) {
  wchar_t path[MAX_PATH];
  DWORD n = GetModuleFileNameW(beside, path, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return;
  wchar_t* slash = wcsrchr(path, L'\\');
  if (!slash || wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - path), file_name) != 0) return;

  std::lock_guard lock(mutex);
  // shared for reading, so the log can be followed while the game runs
  file = _wfsopen(path, L"w", _SH_DENYWR);
}

void info(const char* format, ...) {
  SYSTEMTIME t;
  GetLocalTime(&t);
  std::lock_guard lock(mutex);
  if (!file) return;
  std::fprintf(file, "%02u:%02u:%02u.%03u ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
  va_list args;
  va_start(args, format);
  std::vfprintf(file, format, args);
  va_end(args);
  std::fputc('\n', file);
  std::fflush(file);
}

}  // namespace cvap::log
