// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <expected>
#include <string_view>

#include "base/error.h"
#include "cv/modules.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/game_thread.h"

namespace cvap::cv {

namespace {

struct NameTypes {
  ue::Declarations group{"names"};

  // Used by article grants and shop data checks (research/shops.md).
  struct KismetStringLibrary : ue::Bind {
    explicit KismetStringLibrary(ue::Declarations& group) : Bind(group, "KismetStringLibrary") {}
    ue::StaticFunction<ue::FName(ue::FString)> string_to_name{
        *this, "Conv_StringToName", {"inString"}};
  } strings{group};
};

NameTypes& Types() {
  static auto& types = *new NameTypes;
  return types;
}

}  // namespace

ue::Declarations& NameDeclarations() { return Types().group; }

Result<ue::FName> StringToName(ue::GameThread game_thread, std::u16string_view text) {
  const NameTypes& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  return types.strings.string_to_name.Call(game_thread, text);
}

}  // namespace cvap::cv
