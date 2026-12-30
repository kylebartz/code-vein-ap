// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/display_item.h"

#include <cstdint>
#include <expected>
#include <string_view>

#include "base/error.h"
#include "cv/pickup_notice.h"
#include "cv/ui.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {

// Steam 1.53.93354, research/native-ui.md, "Temporary item evidence".
struct DisplayTypes {
  ue::Declarations group{"display item"};
  UiTypes::GameplayStatics statics{group};
  PickupNotice notice{group};
  ue::Bind indicator{group, "FieldIndicatorUIComponent"};
  ue::Bind instance{group, "AppGameInstance"};
  // Extensions SDK, research/native-ui.md, "Direct item assignment".
  struct ItemContext : ue::Bind {
    static constexpr std::string_view kName = "ItemContext";
    explicit ItemContext(ue::Declarations& declarations)
        : Bind(declarations, kName, Kind::kStruct) {}
    ue::Field<ue::FText> name{*this, "Name"};
    ue::Field<ue::Object> icon{*this, "Icon"};
  } context{group};

  ue::Bind item{group, "ItemArticleBase"};
  ue::Field<ue::StructRef<ItemContext>> article_context{item, "ArticleContext"};
  ue::MemberFunction<ue::Object()> icon{item, "GetIcon", {}};
  ue::Bind texture{group, "Texture2D"};
};

DisplayTypes& Types() {
  static auto& types = *new DisplayTypes;
  return types;
}

// Steam 1.53.93354 Extensions SDK (research/native-ui.md, "Direct item assignment").
// Check the complete nested path before reading the stock texture.
// Name must support owned text operations
// (CPF_IsPlainOldData and CPF_NoDestructor in UE 4.18 would bypass them).
bool MatchesContext(const DisplayTypes& types) {
  const auto item = types.item.Type();
  const auto inner = types.context.Type();
  const auto context = ue::Describe(ue::Property(types.article_context.Found().Address()));
  const auto name = ue::Describe(ue::Property(types.context.name.Found().Address()));
  const auto icon = ue::Describe(ue::Property(types.context.icon.Found().Address()));

  constexpr uint64_t kPlainOrNoDestructor = (1ULL << 30) | (1ULL << 36);
  return ue::StructSize(item) == 0xf8 && ue::StructSize(inner) == 0x90 &&
         ue::Outer(context.field) == item && context.array_dim == 1 && context.offset == 0x68 &&
         ue::detail::PropertyStruct(context.field) == inner && ue::Outer(name.field) == inner &&
         name.offset == 0 && (name.flags & kPlainOrNoDestructor) == 0 &&
         ue::Outer(icon.field) == inner && icon.offset == 0x30 &&
         ue::detail::PropertyClass(icon.field) == types.texture.Type();
}

bool Live(ue::GameThread thread, ue::Object object, const ue::Bind& type) {
  return ue::LiveObject(thread, object.Address()) && !ue::IsTemplate(object) && type.Is(object);
}

bool Current(ue::GameThread thread, const DisplayItemScope& scope, DisplayItemTarget target) {
  const auto& types = Types();
  return scope.Current(thread) && Live(thread, target.instance, types.instance) &&
         Live(thread, target.indicator, types.indicator) &&
         Live(thread, target.icon_source, types.item);
}

}  // namespace

ue::Declarations& DisplayItemDeclarations() { return Types().group; }

Result<ue::Object> DisplayItemIcon(ue::GameThread thread, ue::Object article) {
  thread.Check();
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  if (!MatchesContext(types)) return Fail("unexpected display item name or icon layout");
  if (!Live(thread, article, types.item)) return Fail("no live display item");

  const auto icon = types.icon.Call(thread, article);
  if (!Live(thread, article, types.item) || !Live(thread, icon, types.texture)) {
    return Fail("display item or texture expired during GetIcon");
  }
  if (types.context.icon.Read(types.article_context.Read(article)) != icon) {
    return Fail("display item icon disagrees with GetIcon");
  }
  return icon;
}

Result<void> SubmitDisplayItem(ue::GameThread thread, DisplayItemScope& scope,
                               DisplayItemTarget target, std::u16string_view label) {
  thread.Check();
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  if (label.empty() || label.find(u'\0') != std::u16string_view::npos) {
    return Fail("invalid display item name");
  }
  if (!Current(thread, scope, target)) return Fail("no current display item target");

  const auto checked = DisplayItemIcon(thread, target.icon_source);
  if (!checked) return std::unexpected(checked.error());
  const auto icon = *checked;
  if (!Current(thread, scope, target) || !Live(thread, icon, types.texture)) {
    return Fail("no current stock icon for the display item");
  }

  // SpawnObject supplies a new instance. These checks catch invalid results,
  // but cannot root the object or replace the caller's lifetime guarantee.
  const ue::Class item(types.item.Type().Address());
  const auto fresh = types.statics.spawn_object.Call(thread, item, target.instance);
  const auto valid = [&] {
    return Current(thread, scope, target) && Live(thread, icon, types.texture) &&
           fresh != target.icon_source && Live(thread, fresh, types.item) &&
           ue::ClassOf(fresh) == item && ue::Outer(fresh) == target.instance;
  };
  if (!valid()) return Fail("invalid display item from SpawnObject");
  const auto prepared = scope.Initialize(thread, fresh, label, icon);
  if (!prepared) return prepared;
  if (!valid()) return Fail("display item expired before notification");

  const auto assigned = DisplayItemIcon(thread, fresh);
  if (!assigned) return std::unexpected(assigned.error());
  if (*assigned != icon || !valid()) {
    return Fail("display item lost its stock icon or target");
  }
  return types.notice.Show(thread, target.indicator, fresh, 1);
}

}  // namespace cvap::cv
