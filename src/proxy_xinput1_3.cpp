// xinput1_3.dll proxy: every export forwards to the real DLL in the system directory, loaded on
// first use (never from DllMain). DllMain only starts the mod on its own thread.
#include <windows.h>

#include "mod.hpp"

namespace {

HMODULE real_xinput() {
  static HMODULE module = [] {
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return HMODULE{};
    wcscpy_s(path + n, MAX_PATH - n, L"\\xinput1_3.dll");
    return LoadLibraryW(path);
  }();
  return module;
}

template <typename Fn>
Fn real(LPCSTR name) {
  HMODULE module = real_xinput();
  return module ? reinterpret_cast<Fn>(GetProcAddress(module, name)) : nullptr;
}

constexpr DWORD not_connected = ERROR_DEVICE_NOT_CONNECTED;

}  // namespace

// XInput's own types are only passed through, so pointers stand in for its structs.
#define FORWARD(name, lookup, params, args)                       \
  extern "C" DWORD WINAPI name params {                           \
    static auto fn = real<DWORD(WINAPI*) params>(lookup);         \
    return fn ? fn args : not_connected;                          \
  }

FORWARD(XInputGetState, "XInputGetState", (DWORD user, void* state), (user, state))
FORWARD(XInputSetState, "XInputSetState", (DWORD user, void* vibration), (user, vibration))
FORWARD(XInputGetCapabilities, "XInputGetCapabilities", (DWORD user, DWORD flags, void* caps),
        (user, flags, caps))
FORWARD(XInputGetDSoundAudioDeviceGuids, "XInputGetDSoundAudioDeviceGuids",
        (DWORD user, GUID* render, GUID* capture), (user, render, capture))
FORWARD(XInputGetBatteryInformation, "XInputGetBatteryInformation",
        (DWORD user, BYTE type, void* info), (user, type, info))
FORWARD(XInputGetKeystroke, "XInputGetKeystroke", (DWORD user, DWORD reserved, void* keystroke),
        (user, reserved, keystroke))
FORWARD(XInputGetStateEx, MAKEINTRESOURCEA(100), (DWORD user, void* state), (user, state))
FORWARD(XInputWaitForGuideButton, MAKEINTRESOURCEA(101), (DWORD user, DWORD flags, void* listen),
        (user, flags, listen))
FORWARD(XInputCancelGuideButtonWait, MAKEINTRESOURCEA(102), (DWORD user), (user))
FORWARD(XInputPowerOffController, MAKEINTRESOURCEA(103), (DWORD user), (user))

extern "C" void WINAPI XInputEnable(BOOL enable) {
  static auto fn = real<void(WINAPI*)(BOOL)>("XInputEnable");
  if (fn) fn(enable);
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(module);
    cvap::start(module);
  }
  return TRUE;
}
