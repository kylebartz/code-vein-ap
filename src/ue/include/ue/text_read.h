// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_UE_INCLUDE_UE_TEXT_READ_H_
#define SRC_UE_INCLUDE_UE_TEXT_READ_H_

#ifdef CVAP_DEV
#include <concepts>
#include <cstddef>
#include <functional>
#include <span>
#include <string_view>

#include "base/error.h"
#include "base/memory.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/label.h"
#include "ue/ue.h"

namespace cvap::ue {

// Returns a checked property method ("initialize" or "destroy") of the property class whose table
// this is, or zero. Separate from the label finder, so a draft method that fails its check can't
// affect pickup labels. The development startup installs the build's draft finder.
using TextReadFinder = memory::Address (*)(memory::Address table, std::string_view operation);
void SetTextReadFinder(TextReadFinder finder);
// Whether a finder is installed.
[[nodiscard]] bool HasTextReadFinder();

// A member `FText GetText()` (Steam SDK EditableTextBox:GetText: one owned FText return at 0).
struct TextGetter {
  template <typename T>
    requires std::same_as<T, MemberFunction<FText()>>
  explicit TextGetter(const T& get) : owner(&get.Owner()), function(get.Get()) {}

  const Bind* owner;
  Function function;
};

// KismetTextLibrary:Conv_TextToString (Steam SDK: a borrowed FText at 0, an owned FString at 24).
struct TextToString {
  template <typename T>
    requires std::same_as<T, StaticFunction<FString(FText)>>
  explicit TextToString(const T& convert) : library(&convert.Owner()), function(convert.Get()) {}

  const Bind* library;
  Function function;
};

// Calls `getter` on `object` into an initialized return slot and lends the text to `use`. The
// thunk swaps its result into the slot; the slot is destroyed once on every path, after `use`
// (research/connection-ui.md, "Text entry and ownership"). Errors never contain the text.
[[nodiscard]] Result<void> WithText(GameThread thread, const TextGetter& getter, Object object,
                                    const std::function<Result<void>(const FText&)>& use);

// Converts `text` with KismetTextLibrary:Conv_StringToText (the labels' own declaration; Steam SDK:
// a borrowed FString at 0, an owned FText at 16) into an initialized return slot and lends the
// result to `use`. The thunk copies the string and swaps its result into the slot; the slot is
// destroyed once on every path, after `use`, and the local copy of `text` is wiped
// (research/connection-ui.md, "Dummy draft read"). Errors never contain the text.
[[nodiscard]] Result<void> WithStringText(GameThread thread, const LabelConversion& convert,
                                          std::u16string_view text,
                                          const std::function<Result<void>(const FText&)>& use);

// Overwrites `units` with NULs through volatile stores, which the compiler keeps.
void WipeText(std::span<char16_t> units);

// Converts the borrowed `text` into a zeroed, initialized FString slot and copies it into `into`
// only after its header holds together and the whole text fits: Num within Max, Data present
// exactly for a nonzero Max and the length within `into` are checked before the buffer is read,
// then a terminating NUL and no interior one; the slot is destroyed once on every path. The engine
// frees the string's buffer without overwriting it. Returns the length. Errors never contain the
// text.
[[nodiscard]] Result<std::size_t> CopyText(GameThread thread, const TextToString& convert,
                                           const FText& text, std::span<char16_t> into);

}  // namespace cvap::ue
#endif  // CVAP_DEV

#endif  // SRC_UE_INCLUDE_UE_TEXT_READ_H_
