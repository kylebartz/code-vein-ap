# 2025 client skeleton

The first attempt (never committed upstream) was a CMake + vcpkg project, cross-compiled from
Linux with MinGW. It got as far as dependencies:

*   vcpkg: asio, fmt, minhook, nlohmann-json, openssl, spdlog, websocketapp (presumably
    websocketpp), zlib, valijson
*   git submodules: [apclientpp](https://github.com/black-sliver/apclientpp) and
    [wswrap](https://github.com/black-sliver/wswrap) (Archipelago client library)

A separate experiment hooked `UObject::ProcessEvent` and logged every call (the `[PE]` lines
in `notes-2025.txt`); its source was lost. The new build targets the MSVC ABI (MSVC, or
clang-cl from Linux) instead of MinGW.
