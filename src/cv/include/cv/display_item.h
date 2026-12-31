// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INCLUDE_CV_DISPLAY_ITEM_H_
#define SRC_CV_INCLUDE_CV_DISPLAY_ITEM_H_

#include <string_view>

#include "base/error.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

#ifdef CVAP_DEV

// The caller must protect creation through dispatch and revalidate the attachment
// and HUD. The fake engine is the only provider so far (research/native-ui.md).
class DisplayItemScope {
 public:
  DisplayItemScope() = default;
  DisplayItemScope(const DisplayItemScope&) = delete;
  DisplayItemScope& operator=(const DisplayItemScope&) = delete;
  DisplayItemScope(DisplayItemScope&&) = delete;
  DisplayItemScope& operator=(DisplayItemScope&&) = delete;
  virtual ~DisplayItemScope() = default;

  [[nodiscard]] virtual bool Current(ue::GameThread thread) const = 0;
  // Only a fresh, protected instance may receive an owned name and stock texture.
  [[nodiscard]] virtual Result<void> Initialize(ue::GameThread thread, ue::Object fresh,
                                                std::u16string_view label, ue::Object icon) = 0;
};

#endif

struct DisplayItemTarget {
  ue::Object instance;
  ue::Object indicator;
  ue::Object icon_source;
};

// Returns the borrowed stock texture only if the typed context and GetIcon
// agree. The caller keeps the article live throughout this game-thread call.
[[nodiscard]] Result<ue::Object> DisplayItemIcon(ue::GameThread thread, ue::Object article);

#ifdef CVAP_DEV
// After field readiness, test construction alone. No reference escapes the call.
[[nodiscard]] Result<void> CheckDisplayItem(ue::GameThread thread, ue::Object instance);

// Converts the label before spawning one private article with `label_icon`, or the source's
// stock icon when it is null. Never submits it.
[[nodiscard]] Result<void> CheckDisplayLabel(ue::GameThread thread, ue::Object instance,
                                             ue::Object source, std::u16string_view label,
                                             ue::Object label_icon);

#endif

// One synchronous submission after the caller checks the quiet field
// and resolves its HUD. No inventory change, retry or notice ownership. The row shows
// `label_icon`, a live Texture2D the caller found in this operation, or the stock icon of
// `target.icon_source` when it is null; the source is checked either way and never changed.
[[nodiscard]] Result<void> ShowDisplayLabel(ue::GameThread thread, DisplayItemTarget target,
                                            std::u16string_view label, ue::Object label_icon);

// Resolved on the first tick.
[[nodiscard]] ue::Declarations& DisplayItemDeclarations();

#ifdef CVAP_DEV
// One synchronous attempt. Success means the indicator returned true. It cannot
// establish that the page displayed the row. Never retry a submitted notification.
[[nodiscard]] Result<void> SubmitDisplayItem(ue::GameThread thread, DisplayItemScope& scope,
                                             DisplayItemTarget target, std::u16string_view label);

#endif

}  // namespace cvap::cv
#endif  // SRC_CV_INCLUDE_CV_DISPLAY_ITEM_H_
