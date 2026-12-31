// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

#include "doctest/doctest.h"

#include "base/memory.h"
#include "cv/cv.h"
#include "cv/display_item.h"
#include "cv/fake_display_item.h"
#include "cv/fake_game_thread.h"
#include "ue/declare.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/label.h"
#include "ue/ue.h"

namespace cvap {
namespace {
using memory::Address;
using test::FakeEngine;
using test::display::Trial;

// Steam 1.53.93354 SDK, research/native-ui.md "Direct item assignment".
constexpr std::u16string_view kLabel = u"Hookshot — Sent to Alice";
constexpr Address kName = 104;
constexpr Address kIcon = 152;
using Text = std::array<uint64_t, 3>;
constexpr Text kConverted{101, 102, 1};
constexpr Text kDefault{11, 12, 0};
enum class Outcome : uint8_t { kRejected, kNoSpawn, kInvalidItem, kAssignmentFailed, kAssigned };

struct LabelTrial;
LabelTrial* active = nullptr;

struct LabelTrial {
  Trial t;
  Address text_table = t.memory.Allocate(32);
  Address object_table = t.memory.Allocate(8);
  Address receiver = 0, convert = 0, result = 0, slot = 0;
  bool initialized = false;
  bool converted = false;
  bool spawned = false;
  bool copied = false;
  bool set = false;
  int cleanups = 0;
  std::string_view missing;
  bool retire = false, drop_copy = false, drop_icon = false, empty = false;
  // The Archipelago texture the row shows instead of the stock icon; 0 for the stock icon.
  Address custom = 0;
  Address retire_in_conversion = 0, retire_in_set = 0;

  LabelTrial() {
    active = this;
    t.log.result = t.engine.AddObject("Private", t.log.item, t.log.outer);
    t.memory.Write(t.log.result + kName, kDefault);
    t.memory.Write(t.name_field, text_table);
    t.memory.Write(t.icon_field, object_table);
    t.log.on_spawn = [] {
      CHECK(active->converted);
      CHECK_FALSE(active->spawned);
      CHECK_EQ(active->cleanups, 0);
      active->spawned = true;
    };
    AddConversion();

    t.memory.Write(text_table, &Init);
    t.memory.Write(text_table + 8, &Destroy);
    t.memory.Write(text_table + 16, &Copy);
    t.memory.Write(object_table, &Set);
    ue::SetLabelMethodFinder(&Find);
  }
  ~LabelTrial() {
    ue::SetLabelMethodFinder(nullptr);
    active = nullptr;
  }
  LabelTrial(const LabelTrial&) = delete;
  LabelTrial& operator=(const LabelTrial&) = delete;
  LabelTrial(LabelTrial&&) = delete;
  LabelTrial& operator=(LabelTrial&&) = delete;

  void AddConversion() {
    const auto strings = t.Class("KismetStringLibrary");
    t.engine.AddObject("Default__KismetStringLibrary", strings, 0,
                       FakeEngine::kRfClassDefaultObject);
    const auto names = t.engine.AddFunction(strings, "Conv_StringToName", 0x2400, 24, 16, t.thunk);
    const auto str = t.engine.PropertyClass("StrProperty");
    t.engine.AddProperty(names, "inString", str, 0, 16, 0x80);
    t.engine.AddProperty(names, "ReturnValue", t.engine.PropertyClass("NameProperty"), 16, 8,
                         0x580);

    const auto texts = t.Class("KismetTextLibrary");
    receiver = t.engine.AddObject("Default__KismetTextLibrary", texts, 0,
                                  FakeEngine::kRfClassDefaultObject);
    auto table = t.memory.Allocate(0x200);
    t.memory.Write(receiver, table);
    t.memory.Write(table + 0x1f8, &Convert);
    convert = t.engine.AddFunction(texts, "Conv_StringToText", 0x2400, 40, 16, t.thunk);
    t.engine.AddProperty(convert, "inString", str, 0, 16, 0x80);
    result = t.engine.AddProperty(convert, "ReturnValue", t.engine.PropertyClass("TextProperty"),
                                  16, 24, 0x580);
    t.memory.Write(result, text_table);
  }

  static Address Find(Address table, std::string_view op) {
    if (op == active->missing) return 0;
    if (table == active->text_table) {
      if (op == "initialize") return memory::Read<Address>(table);
      if (op == "destroy") return memory::Read<Address>(table + 8);
      if (op == "copy") return memory::Read<Address>(table + 16);
    }
    if (table == active->object_table && op == "set") return memory::Read<Address>(table);
    return 0;
  }

  static void Init(Address property, Address at) {
    CHECK_EQ(property, active->result);
    active->slot = at;
    CHECK_FALSE(active->initialized);
    active->initialized = true;
    std::memcpy(memory::Pointer(at), kDefault.data(), 24);
  }

  static void Convert(Address self, Address fn, void* params) {
    CHECK_EQ(self, active->receiver);
    CHECK_EQ(fn, active->convert);
    REQUIRE_EQ(active->slot, memory::AddressOf(params) + 16);
    CHECK_EQ(std::memcmp(memory::Pointer(active->slot), kDefault.data(), 24), 0);
    struct Header {
      const char16_t* data;
      int32_t num, max;
    } h{};
    std::memcpy(&h, params, sizeof(h));
    REQUIRE_EQ(h.num, static_cast<int32_t>(kLabel.size() + 1));
    CHECK_EQ(h.num, h.max);
    CHECK(std::u16string_view(h.data, kLabel.size()) == kLabel);
    CHECK_EQ(static_cast<int>(std::span(h.data, kLabel.size() + 1).back()), 0);
    CHECK(active->initialized);
    CHECK_FALSE(active->converted);
    CHECK_EQ(active->cleanups, 0);
    active->converted = true;
    if (!active->empty) std::memcpy(memory::Pointer(active->slot), kConverted.data(), 24);
    if (active->retire) Expire(active->t.log.texture);
    if (active->retire_in_conversion != 0) Expire(active->retire_in_conversion);
  }

  static void Expire(Address object) {
    active->t.memory.Write<int32_t>(object + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
  }

  [[nodiscard]] Address Shown() const { return custom != 0 ? custom : t.log.texture; }

  void UseCustom() {
    custom = t.engine.AddObject("T_Archipelago", ue::ClassOf(ue::Object(t.log.texture)).Address());
  }

  static void Copy(Address prop, Address to, Address from) {
    auto& t = active->t;
    REQUIRE_EQ(from, active->slot);
    REQUIRE_EQ(to, t.log.result + kName);
    CHECK_EQ(prop, t.name_field);
    CHECK_EQ(std::memcmp(memory::Pointer(from), kConverted.data(), 24), 0);
    CHECK(memory::Read<Text>(to) == kDefault);
    CHECK(active->spawned);
    CHECK_EQ(active->cleanups, 0);
    CHECK_FALSE(active->copied);
    active->copied = true;
    if (!active->drop_copy) t.memory.Write(to, kConverted);
  }

  static void Set(Address prop, Address to, Address texture) {
    auto& t = active->t;
    CHECK_EQ(prop, t.icon_field);
    REQUIRE_EQ(to, t.log.result + kIcon);
    CHECK_EQ(texture, active->Shown());
    CHECK(active->spawned);
    CHECK_EQ(active->cleanups, 0);
    CHECK_FALSE(active->set);
    active->set = true;
    if (!active->drop_icon) t.memory.Write(to, texture);
    if (active->retire_in_set != 0) Expire(active->retire_in_set);
  }

  static void Destroy(Address prop, Address at) {
    CHECK_EQ(prop, active->result);
    CHECK_EQ(at, active->slot);
    CHECK(active->initialized);
    ++active->cleanups;
  }

  static void Resolve(ue::GameThread thread) {
    Trial::Resolve(thread);
    auto groups = cv::Declarations();
    const auto names = std::ranges::find_if(groups, [](auto* g) { return g->Name() == "names"; });
    REQUIRE(names != groups.end());
    std::array declarations{*names};
    REQUIRE(ue::Resolve(thread, declarations).errors.empty());
  }

  static void ObserveNotice(Address item) {
    REQUIRE_EQ(item, active->t.log.result);
    CHECK_NE(item, active->t.log.source);
    CHECK(memory::Read<Text>(item + kName) == kConverted);
    CHECK_EQ(memory::Read<Address>(item + kIcon), active->Shown());
  }

  void Preview(bool submitted, bool accepted) {
    t.log.on_notify = &ObserveNotice;
    test::OnGameThread([&](ue::GameThread thread) {
      Resolve(thread);
      const auto stock = memory::Read<std::array<std::byte, 248>>(t.log.source);
      const auto shown = cv::ShowDisplayLabel(thread, t.Target(), kLabel, ue::Object(custom));

      CHECK_EQ(shown.has_value(), accepted);
      CHECK_EQ(t.log.submitted.size(), submitted ? 1U : 0U);
      CHECK_EQ(t.log.spawned, 1);
      CHECK_EQ(cleanups, 1);
      CHECK(memory::Read<std::array<std::byte, 248>>(t.log.source) == stock);
    });
  }

  void Check(Outcome expected) const {
    test::OnGameThread([&](ue::GameThread thread) {
      Resolve(thread);

      auto source = memory::Read<std::array<std::byte, 248>>(t.log.source);
      const auto checked = cv::CheckDisplayLabel(
          thread, t.Target().instance, t.Target().icon_source, kLabel, ue::Object(custom));

      CHECK_EQ(checked.has_value(), expected == Outcome::kAssigned);
      CHECK_EQ(initialized, expected != Outcome::kRejected);
      CHECK_EQ(converted, initialized);
      CHECK_EQ(cleanups, initialized ? 1 : 0);
      CHECK_EQ(spawned, initialized && expected != Outcome::kNoSpawn);

      if (expected == Outcome::kAssignmentFailed) {
        if (drop_copy) CHECK(copied);
        if (drop_icon) CHECK(set);
      } else {
        CHECK_EQ(copied, expected == Outcome::kAssigned);
        CHECK_EQ(set, expected == Outcome::kAssigned);
      }

      CHECK(t.log.submitted.empty());
      CHECK_EQ(t.log.icon_reads, 1);
      CHECK(memory::Read<decltype(source)>(t.log.source) == source);
    });
  }
};

TEST_CASE("display label preview submits one private article even on refusal") {
  LabelTrial x;
  SUBCASE("accepted") { x.Preview(true, true); }
  SUBCASE("declined once") {
    x.t.log.accept = false;
    x.Preview(true, false);
  }
}

TEST_CASE("display label preview skips a failed assignment and a lost indicator") {
  LabelTrial x;
  SUBCASE("lost icon copy") { x.drop_icon = true; }
  SUBCASE("lost name copy") { x.drop_copy = true; }
  SUBCASE("HUD retired during spawn") {
    x.t.log.on_spawn = [] {
      active->spawned = true;
      active->t.memory.Write<int32_t>(active->t.log.hud + FakeEngine::kObjectFlags,
                                      FakeEngine::kRfNeedLoad);
    };
  }
  x.Preview(false, false);
}

TEST_CASE("display label prepares text before construction and releases the temporary") {
  LabelTrial x;
  x.Check(Outcome::kAssigned);
  CHECK(memory::Read<Text>(x.t.log.result + kName) == kConverted);
  CHECK(memory::Read<Address>(x.t.log.result + kIcon) == x.t.log.texture);
}

TEST_CASE("display label refuses incomplete operations before conversion") {
  for (const auto* op : {"initialize", "destroy", "copy", "set"}) {
    LabelTrial x;
    x.missing = op;
    x.Check(Outcome::kRejected);
  }
}

TEST_CASE("display label rejects a stale converter or unowned output") {
  LabelTrial x;
  SUBCASE("retiring conversion receiver") {
    x.t.memory.Write<int32_t>(x.receiver + FakeEngine::kObjectFlags,
                              FakeEngine::kRfClassDefaultObject | FakeEngine::kRfNeedLoad);
  }
  SUBCASE("trivial destruction") {
    x.t.memory.Write<uint64_t>(x.result + FakeEngine::kPropertyFlags, 0x580ULL | (1ULL << 36));
  }
  x.Check(Outcome::kRejected);
}

TEST_CASE("display label cleans up on stale targets or failed assignments") {
  LabelTrial x;
  SUBCASE("icon retired in conversion") {
    x.retire = true;
    x.Check(Outcome::kNoSpawn);
  }
  SUBCASE("conversion left the initial value") {
    x.empty = true;
    x.Check(Outcome::kNoSpawn);
  }
  SUBCASE("factory returned stock") {
    x.t.log.result = x.t.log.source;
    x.Check(Outcome::kInvalidItem);
  }
  SUBCASE("no text copy") {
    x.drop_copy = true;
    x.Check(Outcome::kAssignmentFailed);
  }
  SUBCASE("no texture") {
    x.drop_icon = true;
    x.Check(Outcome::kAssignmentFailed);
  }
}

TEST_CASE("display label shows the Archipelago texture once and leaves the stock article") {
  LabelTrial x;
  x.UseCustom();
  SUBCASE("submitted") { x.Preview(true, true); }
  SUBCASE("checked") {
    x.Check(Outcome::kAssigned);
    CHECK(memory::Read<Address>(x.t.log.result + kIcon) == x.custom);
    CHECK(memory::Read<Address>(x.t.log.source + 0x98) == x.t.log.texture);
  }
}

TEST_CASE("display label refuses a label texture that is not a live Texture2D before conversion") {
  LabelTrial x;
  SUBCASE("another class") { x.custom = x.t.log.hud; }
  SUBCASE("still loading") {
    x.UseCustom();
    LabelTrial::Expire(x.custom);
  }
  x.Check(Outcome::kRejected);
}

TEST_CASE("display label drops the row when the Archipelago texture expires late") {
  LabelTrial x;
  x.UseCustom();
  SUBCASE("during conversion") {
    x.retire_in_conversion = x.custom;
    x.Check(Outcome::kNoSpawn);
  }
  SUBCASE("during spawn") {
    x.t.log.on_spawn = [] {
      active->spawned = true;
      LabelTrial::Expire(active->custom);
    };
    x.Preview(false, false);
  }
  SUBCASE("during assignment") {
    x.retire_in_set = x.custom;
    x.Preview(false, false);
  }
}

TEST_CASE("display label stops when the stock source expired during the texture lookup") {
  LabelTrial x;
  x.UseCustom();
  LabelTrial::Expire(x.t.log.source);
  test::OnGameThread([&](ue::GameThread thread) {
    LabelTrial::Resolve(thread);
    const auto shown = cv::ShowDisplayLabel(thread, x.t.Target(), kLabel, ue::Object(x.custom));

    REQUIRE_FALSE(shown);
    CHECK_EQ(x.t.log.spawned, 0);
    CHECK_FALSE(x.initialized);
    CHECK(x.t.log.submitted.empty());
  });
}
}  // namespace
}  // namespace cvap
