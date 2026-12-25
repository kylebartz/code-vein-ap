// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/save_record.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/error.h"

namespace cvap::cv {

namespace {

constexpr std::u16string_view kVersion = u"CodeVeinAP_Binding_Version";
constexpr std::u16string_view kSlot = u"CodeVeinAP_Binding_Slot";
constexpr std::size_t kBytesPerChunk = 4;

std::u16string ChunkKey(std::size_t index) {
  const std::string digits = std::to_string(index);
  return std::u16string(kSaveRecordPrefix).append(digits.begin(), digits.end());
}

bool IsLine(std::string_view payload) {
  return std::ranges::none_of(
      payload, [](char byte) { return byte == '\0' || byte == '\r' || byte == '\n'; });
}

}  // namespace

Result<SaveRecord> EncodeSaveRecord(int32_t slot, std::string_view payload) {
  if (slot < 0 || payload.empty() || payload.size() > kSaveRecordLimit || !IsLine(payload)) {
    return Fail("invalid character binding record");
  }

  SaveRecord record{{std::u16string(kVersion), 1},
                    {std::u16string(kSlot), slot},
                    {std::u16string(kSaveRecordLength), static_cast<int32_t>(payload.size())}};
  for (std::size_t start = 0; start < payload.size(); start += kBytesPerChunk) {
    uint32_t chunk = 0;
    for (std::size_t byte = 0; byte < kBytesPerChunk && start + byte < payload.size(); ++byte) {
      chunk |= uint32_t{static_cast<unsigned char>(payload[start + byte])} << (byte * 8);
    }
    record.emplace(ChunkKey(start / kBytesPerChunk), std::bit_cast<int32_t>(chunk));
  }
  return record;
}

Result<std::optional<std::string>> DecodeSaveRecord(int32_t slot, const SaveRecord& record) {
  if (record.empty()) return std::nullopt;
  const auto version = record.find(kVersion);
  const auto owner = record.find(kSlot);
  const auto length = record.find(kSaveRecordLength);
  if (version == record.end() || version->second != 1 || owner == record.end() ||
      length == record.end()) {
    return Fail("missing or unsupported character binding header");
  }
  if (slot < 0 || owner->second != slot) return Fail("character binding has the wrong save slot");
  if (length->second <= 0 || std::cmp_greater(length->second, kSaveRecordLimit)) {
    return Fail("invalid character binding length");
  }

  const auto size = static_cast<std::size_t>(length->second);
  std::string payload;
  payload.reserve(size);
  for (std::size_t start = 0; start < size; start += kBytesPerChunk) {
    const auto entry = record.find(ChunkKey(start / kBytesPerChunk));
    if (entry == record.end()) return Fail("truncated character binding");
    auto chunk = std::bit_cast<uint32_t>(entry->second);
    for (std::size_t byte = 0; byte < kBytesPerChunk && start + byte < size; ++byte) {
      payload.push_back(std::bit_cast<char>(static_cast<unsigned char>(chunk & 0xff)));
      chunk >>= 8;
    }
    if (chunk != 0) return Fail("invalid character binding padding");
  }
  if (!IsLine(payload)) return Fail("character binding must be one line");
  return payload;
}

}  // namespace cvap::cv
