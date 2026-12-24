// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A hook on a native function's C++ implementation, with its arguments typed as its declaration
// (ue/declare.h) has them.
//
// A native UFunction's exec thunk is reached only from ProcessEvent and from Blueprint bytecode;
// the game's own C++ calls the implementation directly, without the thunk, and a thunk called from
// Blueprint still has its arguments as bytecode. So the hook goes on the implementation, which
// every caller reaches with the arguments as plain C++ values (research/engine.md, "Hooking a
// native function", measured on SetGameProgress and CheckGameProgress).
//
//   Result<void> RecordDeath(ue::Object world_context, ue::Object target);  // or returning void
//   using DeathHook = ue::NativeHook<decltype(AIDataManager::on_player_death), &RecordDeath>;
//   DeathHook::Install(host, manager.on_player_death);
//
// A member function's observer gets the object it was called on first, then the arguments:
//
//   Result<void> RecordGain(ue::Object component, ue::Object article, int32_t count);
//   using ItemHook =
//       ue::NativeHook<decltype(ItemComponent::rpc_server_gain_item), &RecordGain>;
//
// Its thunk calls the implementation through the vtable, so the hook goes on the bound class's
// (ue/declare.h, FunctionDeclaration::Implementation): a native subclass that overrides it isn't
// hooked. A function that returns a struct by value isn't supported (a member function takes the
// return slot in rdx, a static one in rcx; nothing declared returns one).
#ifndef SRC_UE_INCLUDE_UE_HOOK_H_
#define SRC_UE_INCLUDE_UE_HOOK_H_

#include <chrono>
#include <expected>
#include <format>
#include <type_traits>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "ue/declare.h"

namespace cvap::ue {

namespace detail {

// The hook on the implementation of `Declaration`, a StaticFunction<R(...)> or a
// MemberFunction<R(...)>, whose implementation takes the values P... (a member function's object
// first) and whose observer is Observe(P...).
template <typename Declaration, auto Observe, typename R, typename... P>
class NativeHookOn {
 public:
  // The implementation's C++ type: each value as the game's C++ passes it.
  using Fn = typename Reflected<R>::Raw (*)(typename Reflected<P>::Raw...);

  // Hooks the implementation of `declaration`, which must be resolved; returns where it is. Once:
  // a second call is a no-op.
  [[nodiscard]] static Result<memory::Address> Install(const gml::mod::Host& host,
                                                       const Declaration& declaration) {
    const Result<memory::Address> target = declaration.Implementation();
    if (!target) return target;
    if (const Result<void> hooked = Hook::Install(host, *target); !hooked) {
      return Fail(std::format("hooking {}'s implementation at {:016X}: {}", declaration.FullName(),
                              *target, hooked.error().message));
    }
    timing::Register(std::format("hook {}", declaration.FullName()), &observer_time_);
    return *target;
  }

  // In OnShutdown, as entry::Hook::Forget.
  static void Forget() { Hook::Forget(); }
  [[nodiscard]] static memory::Address Target() { return Hook::Target(); }
  // How long the observer took on each call, under "hook <Class>:<Function>" (base/timing.h).
  [[nodiscard]] static const timing::Timing& ObserverTime() { return observer_time_; }

 private:
  // The return type is spelled out: MSVC refuses a deduced one in the Hook alias below, which
  // names &Typed before the class is complete.
  static std::invoke_result_t<decltype(Observe), P...> Typed(typename Reflected<P>::Raw... raw) {
    const timing::Scope scope(observer_time_);
    return Observe(Reflected<P>::FromRaw(raw)...);
  }
  // A call over 10 us counts as slow: a hot function's observer has a budget of 1 us on average
  // (docs/standards/performance.md).
  static inline timing::Timing observer_time_{std::chrono::microseconds(10)};
  using Hook = entry::Hook<Fn, &Typed>;
};

}  // namespace detail

// One type per hook, as entry::Hook: Observe runs before the implementation, on whatever thread
// called it (the game thread for game logic), returning nothing or a Result; a failure is logged
// and the implementation runs whatever happened.
template <typename Declaration, auto Observe>
class NativeHook;

// A static function's: Observe(A...).
template <typename R, typename... A, auto Observe>
class NativeHook<StaticFunction<R(A...)>, Observe>
    : public detail::NativeHookOn<StaticFunction<R(A...)>, Observe, R, A...> {};

// A member function's: Observe(Object self, A...), `self` the object it was called on (`this`,
// which the x64 convention passes first).
template <typename R, typename... A, auto Observe>
class NativeHook<MemberFunction<R(A...)>, Observe>
    : public detail::NativeHookOn<MemberFunction<R(A...)>, Observe, R, Object, A...> {};

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_HOOK_H_
