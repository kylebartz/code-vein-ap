// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/display_item.h"

#include <array>
#include <cstdint>
#include <string_view>

#include "doctest/doctest.h"

#include "base/memory.h"
#include "cv/fake_display_item.h"
#include "cv/fake_game_thread.h"
#include "cv/grants.h"
#include "ue/declare.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap {
namespace {
using memory::Address;
using test::FakeEngine;
using test::display::Trial;

TEST_CASE("pickup preview rejects counts outside the eight-row trial before touching the field") {
  test::OnGameThread([](ue::GameThread thread) {
    for (const int count : {-1, 0, 9}) {
      const auto result = cv::PreviewPickup(thread, count);
      REQUIRE_FALSE(result);
      CHECK_EQ(result.error().message, "invalid preview count");
    }
  });
}

TEST_CASE("display item construction check stops at the factory result") {
  Trial t;
  t.log.result = t.engine.AddObject("Temporary", t.log.item, t.log.outer);
  t.memory.Write(t.log.result, t.vtable);

  // Steam SDK ItemArticleBase.ArticleContext.Name, also declared in Trial::AddContext.
  const Address name = t.log.result + 0x68;
  using NameBytes = std::array<uint64_t, 3>;
  constexpr NameBytes kOriginal{11, 22, 33};
  t.memory.Write(name, kOriginal);

  bool expected = true;
  SUBCASE("ordinary item") {}
  SUBCASE("null") {
    t.log.result = 0;
    expected = false;
  }
  SUBCASE("stock asset") {
    t.log.result = t.log.source;
    expected = false;
  }
  SUBCASE("derived class") {
    const auto derived = t.engine.MakeClass("Derived", t.log.item, 0xf8);
    t.log.result = t.engine.AddObject("Other", derived, t.log.outer);
    expected = false;
  }
  SUBCASE("template") {
    t.memory.Write<int32_t>(t.log.result + FakeEngine::kObjectFlags,
                            FakeEngine::kRfClassDefaultObject);
    expected = false;
  }

  test::OnGameThread([&](ue::GameThread thread) {
    Trial::Resolve(thread);

    const auto checked = cv::CheckDisplayItem(thread, t.Target().instance);

    CHECK_EQ(checked.has_value(), expected);
    CHECK_EQ(t.log.spawned, 1);
    CHECK_EQ(t.log.icon_reads, 0);
    CHECK(t.log.submitted.empty());
    if (expected) CHECK(memory::Read<NameBytes>(name) == kOriginal);
  });
}

TEST_CASE("display item construction check rejects an invalid outer before spawning") {
  Trial t;
  test::OnGameThread([&](ue::GameThread thread) {
    Trial::Resolve(thread);
    CHECK_FALSE(cv::CheckDisplayItem(thread, {}));
    CHECK_FALSE(cv::CheckDisplayItem(thread, t.Target().indicator));
    t.memory.Write<int32_t>(t.log.outer + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
    CHECK_FALSE(cv::CheckDisplayItem(thread, t.Target().instance));
    CHECK_EQ(t.log.spawned, 0);
  });
}

TEST_CASE("display item creates one private instance per notice through the stock indicator") {
  Trial t;
  test::OnGameThread([&](ue::GameThread thread) {
    Trial::Resolve(thread);
    for (const auto* name : {u"Hookshot — Sent to Alice", u"Hookshot — Sent to Bob"}) {
      t.log.result = t.engine.AddObject("Temporary", t.log.item, t.log.outer);
      REQUIRE(t.Send(thread, name));
    }
    REQUIRE_EQ(t.log.spawned, 2);
    REQUIRE_EQ(t.log.submitted.size(), 2);
    CHECK_NE(t.log.submitted[0], t.log.submitted[1]);
    CHECK_EQ(t.names.at(t.log.submitted[1]), u"Hookshot — Sent to Bob");
    CHECK_EQ(t.names.at(t.log.submitted[0]), u"Hookshot — Sent to Alice");
    CHECK_FALSE(t.names.contains(t.log.source));
  });
}

TEST_CASE("display item rejects unsafe construction before initialization") {
  Trial t;
  t.log.result = t.engine.AddObject("Private", t.log.item, t.log.outer);
  SUBCASE("missing result") { t.log.result = 0; }
  SUBCASE("shared source") {
    t.log.source = t.log.result;
    t.memory.Write(t.log.source, t.vtable);
    t.memory.Write(t.log.source + 0x98, t.log.texture);
  }
  SUBCASE("wrong owner") {
    t.log.result = t.engine.AddObject("Asset", t.log.item, t.engine.Package());
  }
  SUBCASE("wrong type") {
    t.log.result = t.engine.AddObject("Sibling", t.engine.ObjectClass(), t.log.outer);
  }
  SUBCASE("default") {
    t.memory.Write<int32_t>(t.log.result + FakeEngine::kObjectFlags,
                            FakeEngine::kRfClassDefaultObject);
  }
  SUBCASE("archetype") { t.memory.Write<int32_t>(t.log.result + FakeEngine::kObjectFlags, 0x20); }
  SUBCASE("missing icon") { t.log.texture = 0; }
  SUBCASE("wrong icon type") { t.log.texture = t.log.source; }
  SUBCASE("lost scope") { t.current = false; }
  test::OnGameThread([&](ue::GameThread thread) {
    Trial::Resolve(thread);
    CHECK_FALSE(t.Send(thread, u"Hookshot — Sent to Alice"));
    if (t.log.source == t.log.result) CHECK_EQ(t.log.spawned, 1);
    CHECK(t.names.empty());
    CHECK(t.log.submitted.empty());
  });
}

TEST_CASE("display item checks the nested name and texture before creation") {
  Trial t;
  t.log.result = t.engine.AddObject("Private", t.log.item, t.log.outer);
  SUBCASE("wrong texture class") {
    t.memory.Write(t.icon_field + FakeEngine::kPropertyInner, t.log.item);
  }
  SUBCASE("wrong name owner") {
    t.memory.Write(t.name_field + FakeEngine::kObjectOuter, t.log.item);
  }
  SUBCASE("text requires destruction") {
    t.memory.Write<uint64_t>(t.name_field + FakeEngine::kPropertyFlags, 1ULL << 36);
  }
  SUBCASE("text is not plain data") {
    t.memory.Write<uint64_t>(t.name_field + FakeEngine::kPropertyFlags, 1ULL << 30);
  }
  SUBCASE("overlapping fields") {
    t.memory.Write<int32_t>(t.icon_field + FakeEngine::kPropertyOffset, 8);
  }
  SUBCASE("context array") {
    t.memory.Write<int32_t>(t.context + FakeEngine::kPropertyArrayDim, 2);
  }
  SUBCASE("field crosses end") {
    t.memory.Write<int32_t>(t.icon_field + FakeEngine::kPropertyOffset, 144);
  }
  SUBCASE("another field overlaps the name") {
    t.engine.AddProperty(ue::Outer(ue::Property(t.name_field)).Address(), "Other", t.objects, 16,
                         8);
  }

  test::OnGameThread([&](ue::GameThread thread) {
    std::array groups{&cv::DisplayItemDeclarations()};
    const auto result = ue::Resolve(thread, groups);
    CHECK_FALSE(result.errors.empty());
    CHECK_FALSE(cv::DisplayItemDeclarations().Ready());
    CHECK_FALSE(t.Send(thread, u"Hookshot — Sent to Alice"));
    CHECK_EQ(t.log.spawned, 0);
    CHECK(t.log.submitted.empty());
  });
}

TEST_CASE("display item reads a relocated icon and rejects a different getter result") {
  Trial t;
  t.memory.Write<int32_t>(t.icon_field + FakeEngine::kPropertyOffset, 56);
  t.memory.Write<Address>(t.log.source + 0x98, 0);
  t.memory.Write(t.log.source + 0xa0, t.log.texture);

  test::OnGameThread([&](ue::GameThread thread) {
    Trial::Resolve(thread);
    const ue::Object source(t.log.source);
    const auto icon = cv::DisplayItemIcon(thread, source);
    REQUIRE(icon);
    CHECK_EQ(icon->Address(), t.log.texture);

    t.memory.Write<Address>(t.log.source + 0xa0, 0);
    CHECK_FALSE(t.Send(thread, u"Hookshot — Sent to Alice"));
    CHECK_EQ(t.log.spawned, 0);
    CHECK(t.log.submitted.empty());
  });
}

TEST_CASE("display item aborts on failed assignment or invalidation before dispatch") {
  Trial t;
  t.log.result = t.engine.AddObject("Private", t.log.item, t.log.outer);
  SUBCASE("field missing despite valid getter") { t.skip_texture = true; }
  SUBCASE("icon not applied") { t.drop_icon = true; }
  SUBCASE("assignment failed") { t.fail = true; }
  SUBCASE("article lost") { t.retire = t.log.result; }
  SUBCASE("owner lost") { t.retire = t.log.outer; }
  SUBCASE("texture lost") { t.retire = t.log.texture; }
  SUBCASE("HUD lost") { t.retire = t.log.hud; }
  test::OnGameThread([&](ue::GameThread thread) {
    Trial::Resolve(thread);
    CHECK_FALSE(t.Send(thread, u"Hookshot — Sent to Alice"));
    CHECK(t.log.submitted.empty());
  });
}

TEST_CASE("display item refuses empty and truncated names before creation") {
  Trial t;
  test::OnGameThread([&](ue::GameThread thread) {
    Trial::Resolve(thread);
    CHECK_FALSE(t.Send(thread, {}));
    CHECK_FALSE(t.Send(thread, std::u16string_view(u"A\0B", 3)));
    CHECK_EQ(t.log.spawned, 0);
  });
}

TEST_CASE("display item never retries a declined notification") {
  Trial t;
  t.log.accept = false;
  t.log.result = t.engine.AddObject("Private", t.log.item, t.log.outer);
  test::OnGameThread([&](ue::GameThread thread) {
    Trial::Resolve(thread);
    CHECK_FALSE(t.Send(thread, u"Hookshot — Sent to Alice"));
    CHECK_EQ(t.log.submitted.size(), 1);
  });
}

}  // namespace
}  // namespace cvap
