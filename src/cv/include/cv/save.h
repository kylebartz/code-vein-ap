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
using SaveTaskReader = Result<bool> (*)();
struct SavePreparation {
  bool run = true;
  // The guard assigns an attempt when an async request can capture a prepared first
  // snapshot. Zero leaves the native call eligible to run without observing publication.
  uint64_t attempt = 0;
};
using BeforeSave = Result<SavePreparation> (*)(ue::GameThread game_thread, SaveRequest request);

void ConfigureSave(SaveSlotReader slot_reader, BeforeSave prepare, SaveTaskReader task_reader);
// Consumes the game thread's published attempt, or returns zero if none was observed.
// A published task has only started. The caller must verify transition completion and
// that the prepared attempt, slot and live save ID still match before attaching.
[[nodiscard]] uint64_t TakePublishedSaveAttempt(ue::GameThread game_thread);
[[nodiscard]] Result<void> ScheduleSaveHooks();
[[nodiscard]] bool SaveHooksInstalled(ue::GameThread game_thread);
void ForgetSaveHooks();

#ifdef CVAP_DEV
[[nodiscard]] Result<void> CallSaveTaskObserverIdle(ue::GameThread game_thread, int calls);
#endif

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
