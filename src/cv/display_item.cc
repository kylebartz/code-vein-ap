// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/display_item.h"

#include <expected>
#include <string_view>

#include "base/error.h"
#include "cv/modules.h"
#include "cv/pickup_notice.h"
#include "cv/ui.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/label.h"
#include "ue/ue.h"

namespace cvap::cv {

// Steam 1.53.93354, research/native-ui.md, "Temporary item evidence".
struct DisplayTypes {
  ue::Declarations group{"display item"};
  UiTypes::GameplayStatics statics{group};
  PickupNotice notice{group};
  ue::Bind indicator{group, "FieldIndicatorUIComponent"};
  ue::Bind instance{group, "AppGameInstance"};
  ue::Bind texture{group, "Texture2D"};

  // Extensions SDK, research/native-ui.md, "Direct item assignment".
  struct ItemContext : ue::Bind {
    static constexpr std::string_view kName = "ItemContext";
    ItemContext(ue::Declarations& declarations, const ue::Bind& texture)
        : Bind(declarations, kName, Kind::kStruct), icon(*this, "Icon", texture) {}
    ue::DirectField<ue::FText> name{*this, "Name"};
    ue::DirectField<ue::Object> icon;
  } context{group, texture};

  ue::Bind item{group, "ItemArticleBase"};
  ue::DirectField<ue::StructRef<ItemContext>> article_context{item, "ArticleContext", context};
  ue::MemberFunction<ue::Object()> icon{item, "GetIcon", {}};
};

namespace {

DisplayTypes& Types() {
  static auto& types = *new DisplayTypes;
  return types;
}

bool Live(ue::GameThread thread, ue::Object object, const ue::Bind& type) {
  return ue::LiveObject(thread, object.Address()) && !ue::IsTemplate(object) && type.Is(object);
}

ue::Object SpawnItem(ue::GameThread thread, ue::Object instance) {
  const auto& types = Types();
  return types.statics.spawn_object.Call(thread, ue::Class(types.item.Type().Address()), instance);
}

[[nodiscard]] std::unexpected<Error> InvalidSpawn() {
  return Fail("invalid display item from SpawnObject");
}

bool MatchesItem(ue::GameThread thread, ue::Object article, ue::Object instance) {
  const auto& types = Types();
  return Live(thread, article, types.item) &&
         ue::ClassOf(article) == ue::Class(types.item.Type().Address()) &&
         ue::Outer(article) == instance;
}

#ifdef CVAP_DEV
bool Current(ue::GameThread thread, const DisplayItemScope& scope, DisplayItemTarget target) {
  const auto& types = Types();
  return scope.Current(thread) && Live(thread, target.instance, types.instance) &&
         Live(thread, target.indicator, types.indicator) &&
         Live(thread, target.icon_source, types.item);
}

#endif
}  // namespace

ue::Declarations& DisplayItemDeclarations() { return Types().group; }

#ifdef CVAP_DEV
Result<void> CheckDisplayItem(ue::GameThread thread, ue::Object instance) {
  thread.Check();
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());

  if (!Live(thread, instance, types.instance)) return Fail("no live game instance");

  // Inspect only the returned object's metadata before dropping the reference.
  // A second engine call would need protection across reentry (research/native-ui.md).
  const auto fresh = SpawnItem(thread, instance);
  if (!Live(thread, instance, types.instance) || !MatchesItem(thread, fresh, instance)) {
    return InvalidSpawn();
  }
  return {};
}

#endif

Result<ue::Object> DisplayItemIcon(ue::GameThread thread, ue::Object article) {
  thread.Check();
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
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

// Keep construction, assignment and any handoff on this game-thread stack.
// The indicator leaves the page in charge of any accepted item. It does
// not install a root or claim protection across collection (research/native-ui.md).
// The stock source is checked even when the row shows `label_icon`, so a source that expired
// during the caller's lookup stops the row.
[[nodiscard]] static Result<ue::Object> PrepareLabel(ue::GameThread thread, ue::Object instance,
                                                     ue::Object source, std::u16string_view label,
                                                     ue::Object label_icon) {
  thread.Check();
  const auto& types = Types();
  const auto icon = DisplayItemIcon(thread, source);
  if (!icon) return std::unexpected(icon.error());
  if (label_icon && !Live(thread, label_icon, types.texture)) {
    return Fail("no live label texture");
  }
  const ue::Object shown = label_icon ? label_icon : *icon;

  // Convert before construction. Only native property operations touch the
  // private result, with no further ProcessEvent (research/native-ui.md).
  const auto current = [&] {
    return Live(thread, instance, types.instance) && Live(thread, source, types.item) &&
           Live(thread, *icon, types.texture) && Live(thread, shown, types.texture) &&
           types.context.icon.Read(types.article_context.Read(source)) == *icon;
  };
  ue::Object fresh;
  const auto create = [&]() -> Result<ue::Object> {
    if (!current()) return Fail("display source expired during conversion");
    fresh = SpawnItem(thread, instance);
    if (!current() || fresh == source || !MatchesItem(thread, fresh, instance)) {
      return InvalidSpawn();
    }
    return fresh;
  };
  const auto prepared = ue::AssignLabel(
      thread, {TextConversion(), types.article_context, types.context.name, types.context.icon},
      label, shown, create);
  if (!prepared) return std::unexpected(prepared.error());
  if (!current() || !MatchesItem(thread, fresh, instance)) return InvalidSpawn();
  return fresh;
}

#ifdef CVAP_DEV
Result<void> CheckDisplayLabel(ue::GameThread thread, ue::Object instance, ue::Object source,
                               std::u16string_view label, ue::Object label_icon) {
  return PrepareLabel(thread, instance, source, label, label_icon).transform([](ue::Object) {});
}

#endif

Result<void> ShowDisplayLabel(ue::GameThread thread, DisplayItemTarget target,
                              std::u16string_view label, ue::Object label_icon) {
  thread.Check();
  const auto& types = Types();
  if (const auto ready = types.group.Ready(); !ready) return std::unexpected(ready.error());
  const auto current = [&] { return Live(thread, target.indicator, types.indicator); };
  if (!current()) return Fail("no live pickup indicator");

  const auto fresh = PrepareLabel(thread, target.instance, target.icon_source, label, label_icon);
  if (!fresh) return std::unexpected(fresh.error());
  if (!current()) return Fail("pickup indicator expired during label preparation");
  return types.notice.Show(thread, target.indicator, *fresh, 1);
}

#ifdef CVAP_DEV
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
  const auto fresh = SpawnItem(thread, target.instance);
  const auto valid = [&] {
    return Current(thread, scope, target) && Live(thread, icon, types.texture) &&
           fresh != target.icon_source && MatchesItem(thread, fresh, target.instance);
  };
  if (!valid()) return InvalidSpawn();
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

#endif
}  // namespace cvap::cv
