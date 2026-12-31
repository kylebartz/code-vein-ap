// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef TESTS_CV_FAKE_DISPLAY_ITEM_H_
#define TESTS_CV_FAKE_DISPLAY_ITEM_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/display_item.h"
#include "support/fake_memory.h"
#include "ue/declare.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::test::display {
using memory::Address;

// Steam 1.53.93354 SDK, GameplayStatics_SpawnObject and
// FieldIndicatorUIComponentIF_NotifyItemGet (research/native-ui.md).
struct Calls {
  Address spawn = 0, icon = 0, notify = 0;
  Address result = 0, texture = 0, source = 0, item = 0, outer = 0, hud = 0;
  Address assigned = 0;
  int spawned = 0;
  int icon_reads = 0;
  void (*on_spawn)() = nullptr;
  void (*on_notify)(Address) = nullptr;
  bool accept = true;
  std::vector<Address> submitted;
};

inline Calls* calls = nullptr;

inline void ProcessEvent(Address receiver, Address function, void* params) {
  if (function == calls->icon) {
    ++calls->icon_reads;
    REQUIRE((receiver == calls->source || receiver == calls->result));
    const auto icon = receiver == calls->source ? calls->texture : calls->assigned;
    std::memcpy(params, &icon, sizeof(Address));
    return;
  }

  const std::span bytes(static_cast<std::byte*>(params), 24);
  Address object = 0;
  std::memcpy(&object, bytes.data(), sizeof(object));

  if (function == calls->spawn) {
    ++calls->spawned;
    if (calls->on_spawn) calls->on_spawn();
    CHECK(object == calls->item);
    Address outer = 0;
    std::memcpy(&outer, bytes.subspan(8).data(), sizeof(outer));
    CHECK(outer == calls->outer);
    std::memcpy(bytes.subspan(16).data(), &calls->result, sizeof(Address));
    return;
  }

  REQUIRE(function == calls->notify);
  CHECK(receiver == calls->hud);
  int32_t count = 0;
  int32_t grind = 0;
  std::memcpy(&count, bytes.subspan(8).data(), sizeof(count));
  std::memcpy(&grind, bytes.subspan(16).data(), sizeof(grind));
  CHECK_EQ(count, 1);
  CHECK(bytes[12] == std::byte{0});
  CHECK_EQ(grind, 0);
  if (calls->on_notify) calls->on_notify(object);
  calls->submitted.push_back(object);
  bytes[20] = std::byte{calls->accept};
}

constexpr uint64_t kParm = 0x80;
constexpr uint64_t kReturn = 0x580;

struct Trial final : cv::DisplayItemScope {
  test::FakeMemory memory;
  FakeEngine engine{memory};
  Calls log;
  Address objects = engine.PropertyClass("ObjectProperty");
  Address thunk = memory.Allocate(16);
  Address vtable = memory.Allocate(0x200);
  Address context = 0, name_field = 0, icon_field = 0;
  bool skip_texture = false;
  bool current = true;
  bool fail = false;
  bool drop_icon = false;
  Address retire = 0;
  std::map<Address, std::u16string> names;

  Trial() {
    calls = &log;
    ue::SetGlobals(engine.Globals());
    memory.Write(vtable + 0x1F8, &ProcessEvent);
    log.item = engine.MakeClass("ItemArticleBase", engine.ObjectClass(), 0xf8);
    log.outer = engine.AddObject("Game", Class("AppGameInstance"));
    log.texture = engine.AddObject("Icon", Class("Texture2D"));
    log.source = engine.AddObject("Stock", log.item, engine.Package());
    memory.Write(log.source, vtable);
    log.icon = engine.AddFunction(log.item, "GetIcon", 0x400, 8, 0, thunk);
    engine.AddProperty(log.icon, "ReturnValue", objects, 0, 8, kReturn);
    AddContext();
    AddFactory();
    const Address indicator = Class("FieldIndicatorUIComponent");
    log.hud = engine.AddObject("Indicator", indicator);
    memory.Write(log.hud, vtable);
    AddNotices(indicator);
  }
  Trial(const Trial&) = delete;
  Trial& operator=(const Trial&) = delete;
  Trial(Trial&&) = delete;
  Trial& operator=(Trial&&) = delete;
  ~Trial() override { calls = nullptr; }

  Address Class(std::string_view name) { return engine.MakeClass(name, engine.ObjectClass()); }

  // Steam SDK Extensions_classes and Extensions_structs, ArticleContext, Name and Icon.
  void AddContext() {
    const Address type = engine.MakeStruct("ItemContext", 0x90);
    context = engine.AddProperty(log.item, "ArticleContext", engine.PropertyClass("StructProperty"),
                                 0x68, 0x90);
    memory.Write(context + FakeEngine::kPropertyInner, type);
    name_field = engine.AddProperty(type, "Name", engine.PropertyClass("TextProperty"), 0, 24);
    icon_field = engine.AddProperty(type, "Icon", objects, 0x30, 8);
    memory.Write(icon_field + FakeEngine::kPropertyInner,
                 ue::ClassOf(ue::Object(log.texture)).Address());
    memory.Write(log.source + 0x98, log.texture);
  }

  void AddFactory() {
    const Address statics = Class("GameplayStatics");
    memory.Write(
        engine.AddObject("Default__GameplayStatics", statics, 0, FakeEngine::kRfClassDefaultObject),
        vtable);
    log.spawn = engine.AddFunction(statics, "SpawnObject", 0x2400, 24, 16, thunk);
    engine.AddProperty(log.spawn, "ObjectClass", engine.PropertyClass("ClassProperty"), 0, 8,
                       kParm);
    engine.AddProperty(log.spawn, "Outer", objects, 8, 8, kParm);
    engine.AddProperty(log.spawn, "ReturnValue", objects, 16, 8, kReturn);
  }

  void AddNotices(Address indicator) {
    constexpr std::array<std::pair<std::string_view, int64_t>, 13> kBuilds = {{
        {"None", 0},
        {"LightWeight", 1},
        {"HeavyWeight", 2},
        {"Sharpen", 3},
        {"KetsugiSpecialization", 4},
        {"SuckSpecialization", 5},
        {"ElementalFireProperty", 6},
        {"ElementalIceProperty", 7},
        {"ElementalThunderProperty", 8},
        {"VenomStatusAilmentProperty", 9},
        {"StunStatusAilmentProperty", 10},
        {"VanishStatusAilmentProperty", 11},
        {"SlowStatusAilmentProperty", 12},
    }};
    const Address builds = engine.MakeEnum("EArmamentDegenerationBuildType", kBuilds);
    for (const auto owner : {Class("FieldIndicatorUIComponentIF"), indicator}) {
      const Address fn = engine.AddFunction(owner, "NotifyItemGet", 0x400, 24, 20, thunk);
      engine.AddProperty(fn, "Item", objects, 0, 8, kParm);
      engine.AddProperty(fn, "Count", engine.PropertyClass("IntProperty"), 8, 4, kParm);
      const auto type = engine.AddProperty(fn, "DegenerationType",
                                           engine.PropertyClass("ByteProperty"), 12, 1, kParm);
      memory.Write(type + FakeEngine::kPropertyInner, builds);
      engine.AddProperty(fn, "Grind", engine.PropertyClass("IntProperty"), 16, 4, kParm);
      const auto result = engine.AddProperty(fn, "ReturnValue",
                                             engine.PropertyClass("BoolProperty"), 20, 1, kReturn);
      memory.Write<uint8_t>(result + FakeEngine::kBoolFieldMask, 0xff);
      if (owner == indicator) log.notify = fn;
    }
  }

  [[nodiscard]] bool Current(ue::GameThread /*thread*/) const override { return current; }
  [[nodiscard]] Result<void> Initialize(ue::GameThread /*thread*/, ue::Object fresh,
                                        std::u16string_view label, ue::Object icon) override {
    CHECK(icon.Address() == log.texture);
    REQUIRE(fresh.Address() != log.source);
    if (fail) return Fail("simulated text failure");
    memory.Write(fresh.Address(), vtable);
    if (!skip_texture) memory.Write(fresh.Address() + 0x98, icon.Address());
    log.assigned = drop_icon ? 0 : icon.Address();
    if (retire != 0) {
      memory.Write<int32_t>(retire + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
    }
    names.emplace(fresh.Address(), label);
    return {};
  }

  static void Resolve(ue::GameThread thread) {
    std::array groups{&cv::DisplayItemDeclarations()};
    const auto result = ue::Resolve(thread, groups);
    for (const auto& error : result.errors) CHECK_MESSAGE(false, error.message);
    REQUIRE(result.errors.empty());
  }

  [[nodiscard]] cv::DisplayItemTarget Target() const {
    return {.instance = ue::Object(log.outer),
            .indicator = ue::Object(log.hud),
            .icon_source = ue::Object(log.source)};
  }

  [[nodiscard]] Result<void> Send(ue::GameThread thread, std::u16string_view label) {
    return cv::SubmitDisplayItem(thread, *this, Target(), label);
  }
};
}  // namespace cvap::test::display
#endif  // TESTS_CV_FAKE_DISPLAY_ITEM_H_
