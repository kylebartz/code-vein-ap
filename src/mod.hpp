#pragma once
#include <windows.h>

namespace cvap {

// Called from DllMain: starts the mod on a new thread and returns at once.
void start(HMODULE self);

}  // namespace cvap
