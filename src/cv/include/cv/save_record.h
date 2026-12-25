// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_SAVE_RECORD_H_
#define SRC_CV_INCLUDE_CV_SAVE_RECORD_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "base/error.h"

namespace cvap::cv {

// The character progress table's reserved integer keys. The positive byte length commits
// version 1. Keys past that length may remain after a shorter write.
inline constexpr std::u16string_view kSaveRecordPrefix = u"CodeVeinAP_Binding_";
inline constexpr std::u16string_view kSaveRecordLength = u"CodeVeinAP_Binding_Length";
inline constexpr std::size_t kSaveRecordLimit = 4096;
inline constexpr int32_t kInvalidatedSaveRecordLength = -1;

using SaveRecord = std::map<std::u16string, int32_t, std::less<>>;

[[nodiscard]] Result<SaveRecord> EncodeSaveRecord(int32_t slot, std::string_view payload);
// A legacy load or character creation can zero the previous carrier's entire namespace.
[[nodiscard]] bool IsEmptySaveRecord(const SaveRecord& record);
[[nodiscard]] bool IsInvalidatedSaveRecord(const SaveRecord& record);

[[nodiscard]] Result<std::optional<std::string>> DecodeSaveRecord(int32_t slot,
                                                                  const SaveRecord& record);

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_SAVE_RECORD_H_
