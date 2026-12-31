// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_UE_INCLUDE_UE_LABEL_H_
#define SRC_UE_INCLUDE_UE_LABEL_H_

#include <concepts>
#include <cstddef>
#include <functional>
#include <string_view>

#include "base/error.h"
#include "base/memory.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

#ifdef CVAP_DEV
namespace cvap::ue {

// Installed before the first game tick. Returns zero for an unsupported table or operation.
using LabelMethodFinder = memory::Address (*)(memory::Address table, std::string_view operation);
void SetLabelMethodFinder(LabelMethodFinder finder);

struct LabelConversion {
  template <typename T>
    requires std::same_as<T, StaticFunction<FText(FString)>>
  explicit LabelConversion(const T& convert) : library(&convert.Owner()), function(convert.Get()) {}

  const Bind* library;
  Function function;
};

// Only a fresh, private object returned by create may be modified. The caller
// validates the source, outer and icon across reentry and discards the object
// on any failure. The game owns both destination fields from construction.
struct LabelFields {
  template <typename D, typename Text, typename Image>
    requires std::same_as<Text, FText> && std::same_as<Image, Object>
  LabelFields(LabelConversion convert, const DirectField<StructRef<D>>& container,
              const DirectField<Text>& text, const DirectField<Image>& image)
      : library(convert.library),
        function(convert.function),
        context(&container),
        name(&text),
        icon(&image),
        texture(image.target_),
        text_offset(container.offset_ + text.offset_),
        icon_offset(container.offset_ + image.offset_) {}

  const Bind* library;
  Function function;
  const Member* context;
  const Member* name;
  const Member* icon;
  const Bind* texture;
  std::size_t text_offset;
  std::size_t icon_offset;
};

// Convert before create. Destroy the conversion result after copying into
// the initialized destination, even if creation or either assignment fails.
[[nodiscard]] Result<void> AssignLabel(GameThread thread, const LabelFields& fields,
                                       std::u16string_view label, Object texture,
                                       const std::function<Result<Object>()>& create);
}  // namespace cvap::ue
#endif
#endif  // SRC_UE_INCLUDE_UE_LABEL_H_
