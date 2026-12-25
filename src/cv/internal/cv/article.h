// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_CV_INTERNAL_CV_ARTICLE_H_
#define SRC_CV_INTERNAL_CV_ARTICLE_H_

#include <cstdint>
#include <optional>
#include <string_view>

#include "base/error.h"
#include "cv/inventory.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

enum class ArticleKind : uint8_t { kItem, kUniqueItem, kWeapon, kVeil, kBloodCode, kGift };

// Valid for the current game-thread operation only.
struct Article {
  ue::Object object;
  ArticleKind kind;
};

[[nodiscard]] Result<Article> LoadArticle(ue::GameThread game_thread, std::string_view asset);
// An equipment level filters the count to untransformed copies at that level.
[[nodiscard]] Result<InventoryCount> CountArticle(ue::GameThread game_thread, ue::Object player,
                                                  Article article,
                                                  std::optional<int32_t> level = std::nullopt);

}  // namespace cvap::cv

#endif  // SRC_CV_INTERNAL_CV_ARTICLE_H_
