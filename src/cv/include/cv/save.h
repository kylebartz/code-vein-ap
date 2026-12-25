// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_SAVE_H_
#define SRC_CV_INCLUDE_CV_SAVE_H_

#include <cstdint>

#include "base/error.h"
#include "base/memory.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"

namespace cvap::cv {

using SaveSlotReader = Result<int32_t> (*)(memory::Address manager);
struct SaveRequest {
  int32_t slot;
  bool async;
};
using BeforeSave = Result<bool> (*)(ue::GameThread game_thread, SaveRequest request);

void ConfigureSave(SaveSlotReader slot_reader, BeforeSave prepare);
[[nodiscard]] Result<void> ScheduleSaveHooks();
[[nodiscard]] bool SaveHooksInstalled(ue::GameThread game_thread);
void ForgetSaveHooks();

// True if the native guard allowed the writer to run. False means it deferred the request.
[[nodiscard]] Result<bool> RequestCharacterSave(ue::GameThread game_thread, SaveRequest request);
[[nodiscard]] Result<int32_t> CharacterSlot(ue::GameThread game_thread);
[[nodiscard]] Result<SaveRecord> ReadSaveRecord(ue::GameThread game_thread);
// Makes the carrier fail closed if the game writes while a binding operation has failed
// and the development host has removed the save guards.
[[nodiscard]] Result<void> InvalidateSaveRecord(ue::GameThread game_thread);
[[nodiscard]] Result<void> WriteSaveRecord(ue::GameThread game_thread, const SaveRecord& record);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_SAVE_H_
