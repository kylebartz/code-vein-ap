#include "mod.hpp"

#include <psapi.h>

#include "log.hpp"

namespace cvap {
namespace {

DWORD WINAPI run(LPVOID self) {
  log::open(static_cast<HMODULE>(self), L"code-vein-ap.log");
  log::info("code-vein-ap " CVAP_VERSION " loaded (pid %lu)", GetCurrentProcessId());

  HMODULE game = GetModuleHandleW(nullptr);
  MODULEINFO info{};
  if (GetModuleInformation(GetCurrentProcess(), game, &info, sizeof info)) {
    log::info("game image at %p, %lu bytes", info.lpBaseOfDll, info.SizeOfImage);
  }
  return 0;
}

}  // namespace

void start(HMODULE self) {
  if (HANDLE thread = CreateThread(nullptr, 0, run, self, 0, nullptr)) CloseHandle(thread);
}

}  // namespace cvap
