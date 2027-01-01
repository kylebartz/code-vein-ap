// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/button_events.h"

#include <array>
#include <bit>
#include <cstdint>
#include <thread>

#include "doctest/doctest.h"
#include "gml/mod.h"
#include "gml/mod_abi.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/fake_game_thread.h"
#include "support/fake_host.h"
#include "ue/game_thread.h"

namespace cvap::cv {
namespace {

using Edge = void (*)(void*);
using Click = void* (*)(void*, void*);

struct Button {
  int presses = 0;
  int releases = 0;
  int clicks = 0;
};

void Press(void* self) { ++static_cast<Button*>(self)->presses; }
void Release(void* self) { ++static_cast<Button*>(self)->releases; }
void* Clicked(void* self, void* reply) {
  ++static_cast<Button*>(self)->clicks;
  return reply;
}

struct Observers {
  Observers(const Observers&) = delete;
  Observers& operator=(const Observers&) = delete;
  Observers(Observers&&) = delete;
  Observers& operator=(Observers&&) = delete;

  Observers() {
    StopButtonEvents();
    test::UseFakeHost();
  }
  ~Observers() {
    StopButtonEvents();
    test::UseFakeHost();
  }

  [[nodiscard]] static Result<void> Prepare() {
    return PrepareButtonEvents(gml::mod::CurrentHost(), std::bit_cast<memory::Address>(&Press),
                               std::bit_cast<memory::Address>(&Release),
                               std::bit_cast<memory::Address>(&Clicked));
  }

  void Install() {
    test::AcceptHooks();
    REQUIRE(Prepare());
    REQUIRE(ButtonEventsReady());
    REQUIRE(test::Hooks().size() == 3);
    press = memory::Function<Edge>(memory::AddressOf(test::Hooks().at(0).detour));
    release = memory::Function<Edge>(memory::AddressOf(test::Hooks().at(1).detour));
    click = memory::Function<Click>(memory::AddressOf(test::Hooks().at(2).detour));
  }

  Button first;
  Button second;
  Edge press = nullptr;
  Edge release = nullptr;
  Click click = nullptr;
  std::array<ButtonWatch, 2> controls{
      ButtonWatch{.address = memory::AddressOf(&first), .control = 2},
      ButtonWatch{.address = memory::AddressOf(&second), .control = 4}};
};

TEST_CASE_FIXTURE(Observers, "a partial button installation leaves the observers inert") {
  gml_mod_host raw = gml::mod::CurrentHost().Raw();
  raw.ctx = static_cast<void*>(&press);
  raw.hook = [](void* context, void* target, void* detour, void** original) {
    auto& installed = *static_cast<Edge*>(context);
    if (installed != nullptr) return 1;
    installed = memory::Function<Edge>(memory::AddressOf(detour));
    *original = target;
    return 0;
  };
  gml::mod::CurrentHost() = gml::mod::Host(raw);
  REQUIRE_FALSE(Prepare());
  REQUIRE(press != nullptr);
  CHECK_FALSE(ButtonEventsReady());
  test::OnGameThread([&](ue::GameThread thread) {
    CHECK_FALSE(WatchButtons(thread, 12, controls));
    press(&first);
    CHECK_EQ(first.presses, 1);
    CHECK_EQ(DrainButtons(thread).count, 0);
  });
}

TEST_CASE_FIXTURE(Observers, "button observations need all three approved handlers") {
  CHECK_FALSE(Prepare());
  test::AcceptHooks();
  CHECK_FALSE(PrepareButtonEvents(gml::mod::CurrentHost(), 1, 0, 3));
  CHECK_FALSE(PrepareButtonEvents(gml::mod::CurrentHost(), 1, 2, 1));
  CHECK_FALSE(ButtonEventsReady());
  CHECK(test::Hooks().empty());
  test::OnGameThread([&](ue::GameThread thread) {
    CHECK_FALSE(WatchButtons(thread, 12, controls));
    CHECK_EQ(DrainButtons(thread).count, 0);
  });
}

TEST_CASE_FIXTURE(Observers,
                  "only watched buttons record edges and the game's reply passes through") {
  Install();
  REQUIRE(Prepare());
  CHECK_EQ(test::Hooks().size(), 3);
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(WatchButtons(thread, 71, controls));
    REQUIRE(CallButtonObserversIdle(thread, 10));
    Button foreign;
    int reply = 0;
    press(&foreign);
    CHECK_EQ(click(&foreign, &reply), &reply);
    CHECK_EQ(foreign.presses, 1);
    CHECK_EQ(foreign.clicks, 1);
    press(&second);
    release(&second);
    CHECK_EQ(click(&second, &reply), &reply);
    press(&first);
    CHECK_EQ(second.presses, 1);
    CHECK_EQ(second.releases, 1);
    CHECK_EQ(second.clicks, 1);
    CHECK_EQ(first.presses, 1);

    const auto batch = DrainButtons(thread);
    REQUIRE(batch.owner == 71);
    REQUIRE(batch.id != 0);
    REQUIRE(batch.count == 4);
    CHECK_FALSE(batch.overflow);
    CHECK_EQ(batch.events.at(0).control, 4);
    CHECK_EQ(batch.events.at(0).edge, ButtonEdge::kPressed);
    CHECK_EQ(batch.events.at(1).control, 4);
    CHECK_EQ(batch.events.at(1).edge, ButtonEdge::kReleased);
    CHECK_EQ(batch.events.at(2).control, 4);
    CHECK_EQ(batch.events.at(2).edge, ButtonEdge::kClicked);
    CHECK_EQ(batch.events.at(3).control, 2);
    const auto next = DrainButtons(thread);
    CHECK_EQ(next.count, 0);
    CHECK(next.id != batch.id);
  });
}

TEST_CASE_FIXTURE(Observers, "a bad button watch retires the old controls and their queued edges") {
  Install();
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(WatchButtons(thread, 11, controls));
    press(&first);
    auto bad = controls;
    SUBCASE("duplicate address") { bad.back().address = bad.front().address; }
    SUBCASE("duplicate control") { bad.back().control = bad.front().control; }
    SUBCASE("missing address") { bad.front().address = 0; }
    SUBCASE("missing control") { bad.back().control = 0; }
    CHECK_FALSE(WatchButtons(thread, 12, bad));
    release(&first);
    CHECK_EQ(DrainButtons(thread).count, 0);
    CHECK_FALSE(WatchButtons(thread, 0, controls));
    CHECK_FALSE(WatchButtons(thread, 13, {}));
  });
}

TEST_CASE_FIXTURE(Observers, "overflow discards every button edge until the drain") {
  Install();
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(WatchButtons(thread, 5, controls));
    for (int i = 0; i < 16; ++i) press(&first);
    CHECK_EQ(DrainButtons(thread).count, 16);
    for (int i = 0; i < 17; ++i) press(&first);
    release(&first);
    const auto lost = DrainButtons(thread);
    CHECK(lost.overflow);
    CHECK_EQ(lost.owner, 5);
    CHECK_EQ(lost.count, 0);
    CHECK_EQ(first.presses, 33);
    CHECK_EQ(first.releases, 1);

    press(&second);
    const auto next = DrainButtons(thread);
    REQUIRE(next.count == 1);
    CHECK_FALSE(next.overflow);
    CHECK_EQ(next.events.front().control, 4);
  });
}

TEST_CASE_FIXTURE(Observers, "button edges cannot cross mounts, threads or shutdown") {
  Install();
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(ue::IsGameThread());
    REQUIRE(WatchButtons(thread, 5, controls));
    press(&first);
    REQUIRE(WatchButtons(thread, 6, controls));
    std::jthread([&] { press(&first); }).join();
    const auto batch = DrainButtons(thread);
    CHECK_EQ(batch.owner, 6);
    CHECK_EQ(batch.count, 0);
    CHECK_EQ(first.presses, 2);

    press(&first);
    ForgetButtons(thread);
    release(&first);
    CHECK_EQ(DrainButtons(thread).count, 0);
    REQUIRE(WatchButtons(thread, 7, controls));
    press(&first);
    StopButtonEvents();
    release(&first);
    CHECK_EQ(first.releases, 2);
    CHECK_FALSE(ButtonEventsReady());
    CHECK_EQ(DrainButtons(thread).count, 0);
    test::UseFakeHost();
    Install();
    release(&first);
    CHECK_EQ(DrainButtons(thread).count, 0);
  });
}

}  // namespace
}  // namespace cvap::cv
