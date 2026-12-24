// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/hook.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"
#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "support/fake_host.h"
#include "support/fake_memory.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/task_queue.h"
#include "ue/ue.h"

namespace cvap {

namespace {

using memory::Address;
using test::FakeEngine;

// EPropertyFlags and EFunctionFlags (UE 4.18): CPF_Parm, CPF_ReturnParm; FUNC_Native|FUNC_Static.
constexpr uint64_t kParm = 0x80;
constexpr uint64_t kReturnParm = 0x480;
constexpr uint32_t kNativeStatic = 0x400 | 0x2000;

// The implementations the game's C++ would have: what a hook's original runs.
bool is_dying_ran = false;
bool IsDyingImplementation(void* target) {
  is_dying_ran = true;
  return memory::AddressOf(target) == 0x1000;
}
std::string& SetSymbol() {
  static std::string symbol;
  return symbol;
}
void SetGameProgressImplementation(const void* symbol, void* /*world*/, bool /*flag*/) {
  SetSymbol() = ue::FString(memory::AddressOf(symbol)).Text();
}

// The finder build/ gives, here by name: the functions above.
Result<Address> FindImplementations(std::string_view function, Address /*thunk*/) {
  if (function == "CharacterHelper:IsDying") {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
    return reinterpret_cast<Address>(&IsDyingImplementation);
  }
  if (function == "AppSaveManager:SetGameProgress") {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
    return reinterpret_cast<Address>(&SetGameProgressImplementation);
  }
  return Fail("no pattern");
}

// research/engine.md's CharacterHelper:IsDying(target) -> bool and
// AppSaveManager:SetGameProgress(Symbol, WorldContextObject, Flag), both static and native.
struct NativeEngine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address code = memory.Allocate(16);  // their thunks: a ret each
  Address helper = fake.MakeClass("CharacterHelper", fake.ObjectClass());
  Address is_dying = fake.AddFunction(helper, "IsDying", kNativeStatic, 9, 8, code);
  Address save = fake.MakeClass("AppSaveManager", fake.ObjectClass());
  Address set_progress = fake.AddFunction(save, "SetGameProgress", kNativeStatic, 25, 0xFFFF, code);
  Address not_native = fake.AddFunction(save, "Unbound", kNativeStatic, 0, 0xFFFF, 0);

  NativeEngine() {
    memory.Write<uint8_t>(code, 0xC3);
    ue::Globals globals = fake.Globals();
    globals.find_implementation = &FindImplementations;
    ue::SetGlobals(globals);
    test::UseFakeHost();

    const Address object = fake.PropertyClass("ObjectProperty");
    const Address boolean = fake.PropertyClass("BoolProperty");
    fake.AddProperty(is_dying, "target", object, 0, 8, kParm);
    const Address dying = fake.AddProperty(is_dying, "ReturnValue", boolean, 8, 1, kReturnParm);
    memory.Write<uint8_t>(dying + FakeEngine::kBoolFieldMask, 0xFF);
    fake.AddProperty(set_progress, "Symbol", fake.PropertyClass("StrProperty"), 0, 16, kParm);
    fake.AddProperty(set_progress, "WorldContextObject", object, 16, 8, kParm);
    const Address flag = fake.AddProperty(set_progress, "Flag", boolean, 24, 1, kParm);
    memory.Write<uint8_t>(flag + FakeEngine::kBoolFieldMask, 0xFF);
  }
};

struct Natives {
  ue::Declarations group{"natives"};
  struct Helper : ue::Bind {
    explicit Helper(ue::Declarations& g) : Bind(g, "CharacterHelper") {}
    ue::StaticFunction<bool(ue::Object target)> is_dying{*this, "IsDying", {"target"}};
  } helper{group};
  struct Save : ue::Bind {
    explicit Save(ue::Declarations& g) : Bind(g, "AppSaveManager") {}
    ue::StaticFunction<void(ue::FString symbol, ue::Object world, bool flag)> set_progress{
        *this, "SetGameProgress", {"Symbol", "WorldContextObject", "Flag"}};
    ue::StaticFunction<void()> unbound{*this, "Unbound", {}};
  } save{group};

  void Resolve() {
    ue::TaskQueue queue;
    queue.RunQueued();
    REQUIRE(queue.Run(
        [&](ue::GameThread game_thread) {
          const std::array groups = {&group};
          CHECK(ue::Resolve(game_thread, groups).errors.empty());
        },
        std::chrono::seconds(1)));
  }
};

// What the hooks saw.
ue::Object dying_target;
void ObserveIsDying(ue::Object target) { dying_target = target; }
std::string& ObservedSymbol() {
  static std::string symbol;
  return symbol;
}
bool observed_flag = false;
Result<void> ObserveSetGameProgress(ue::FString symbol, ue::Object /*world*/, bool flag) {
  ObservedSymbol() = symbol.Text();
  observed_flag = flag;
  return Fail("observed");  // logged; the implementation still runs
}
void ObserveNothing() {}

using IsDyingHook = ue::NativeHook<decltype(Natives::Helper::is_dying), &ObserveIsDying>;
using SetProgressHook =
    ue::NativeHook<decltype(Natives::Save::set_progress), &ObserveSetGameProgress>;
using UnboundHook = ue::NativeHook<decltype(Natives::Save::unbound), &ObserveNothing>;

// The detour the fake host was given for `target`.
template <typename Fn>
Fn DetourOf(Address target) {
  for (const test::FakeHook& hook : test::Hooks()) {
    if (memory::AddressOf(hook.target) == target) {
      return memory::Function<Fn>(memory::AddressOf(hook.detour));
    }
  }
  FAIL("no hook on the target");
  return nullptr;
}

}  // namespace

TEST_CASE("a native hook gets the implementation's arguments typed, then runs it") {
  NativeEngine e;
  Natives natives;
  natives.Resolve();
  test::AcceptHooks();
  const gml::mod::Host& host = gml::mod::CurrentHost();

  const Result<Address> target = IsDyingHook::Install(host, natives.helper.is_dying);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
  REQUIRE_EQ(target, Result<Address>(reinterpret_cast<Address>(&IsDyingImplementation)));
  CHECK_EQ(IsDyingHook::Target(), *target);

  const uint64_t observed_before = IsDyingHook::ObserverTime().Peek().count;
  const auto is_dying = DetourOf<IsDyingHook::Fn>(*target);
  CHECK(is_dying(memory::Pointer(0x1000)));
  CHECK(is_dying_ran);
  CHECK_EQ(dying_target, ue::Object(0x1000));

  // The observer's time is kept, and listed under the function's name.
  CHECK_EQ(IsDyingHook::ObserverTime().Peek().count, observed_before + 1);
  const std::vector<timing::Named> timings = timing::Registered();
  const auto listed =
      std::ranges::find(timings, "hook CharacterHelper:IsDying", &timing::Named::name);
  REQUIRE(listed != timings.end());
  CHECK_EQ(listed->timing, &IsDyingHook::ObserverTime());

  // An FString by address, as the game's C++ passes `const FString&`.
  REQUIRE(SetProgressHook::Install(host, natives.save.set_progress));
  test::FakeMemory& memory = e.memory;
  const Address text = memory.Allocate(64);
  memory.WriteU16string(text, u"Boss_PDFixed09_Main");
  const Address symbol = memory.Allocate(16);
  memory.Write(symbol, text);
  memory.Write<int32_t>(symbol + 8, 20);
  memory.Write<int32_t>(symbol + 12, 20);
  test::Logged().clear();
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- a function as the game has it
  DetourOf<SetProgressHook::Fn>(reinterpret_cast<Address>(&SetGameProgressImplementation))(
      memory::Pointer(symbol), nullptr, true);
  CHECK_EQ(ObservedSymbol(), "Boss_PDFixed09_Main");
  CHECK(observed_flag);
  CHECK_EQ(SetSymbol(), "Boss_PDFixed09_Main");
  CHECK_EQ(test::Logged(), std::vector<std::string>{"error: hook: observed"});
}

TEST_CASE("a native hook fails when there is no implementation to hook, or the host refuses") {
  const NativeEngine e;
  Natives natives;
  const gml::mod::Host& host = gml::mod::CurrentHost();

  const Result<Address> unresolved = UnboundHook::Install(host, natives.save.unbound);
  REQUIRE_FALSE(unresolved);
  CHECK_EQ(unresolved.error().message, "AppSaveManager:Unbound isn't resolved");

  natives.Resolve();
  const Result<Address> not_native = UnboundHook::Install(host, natives.save.unbound);
  REQUIRE_FALSE(not_native);
  CHECK_EQ(not_native.error().message, "AppSaveManager:Unbound isn't a native function");

  // The host refuses hooks until AcceptHooks: a fresh hook type, as entry::Hook keeps one target.
  using Refused = ue::NativeHook<decltype(Natives::Helper::is_dying), +[](ue::Object) {}>;
  const Result<Address> refused = Refused::Install(host, natives.helper.is_dying);
  REQUIRE_FALSE(refused);
  CHECK_EQ(refused.error().message,
           std::format("hooking CharacterHelper:IsDying's implementation at {:016X}: hooking "
                       "{:016X} failed",
                       // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- as above
                       reinterpret_cast<Address>(&IsDyingImplementation),
                       // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- as above
                       reinterpret_cast<Address>(&IsDyingImplementation)));
  CHECK_EQ(Refused::Target(), 0);
}

}  // namespace cvap
