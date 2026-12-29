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
// When the thunk calls through the vtable, the hook goes on the bound class's
// (ue/declare.h, FunctionDeclaration::Implementation): a native subclass that overrides it isn't
// hooked. A member function returning FName takes its result slot in rdx. Its observer runs
// after the call with the copied FName, self, and the declared arguments.
#ifndef SRC_UE_INCLUDE_UE_HOOK_H_
#define SRC_UE_INCLUDE_UE_HOOK_H_

#include <chrono>
#include <cstddef>
#include <expected>
#include <format>
#include <tuple>
#include <type_traits>
#include <utility>

#include "gml/mod.h"

#include "base/entry.h"
#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "ue/containers.h"
#include "ue/declare.h"

namespace cvap::ue {

namespace detail {

template <typename Declaration, typename Call, bool Guarded = false>
class NativeHookOn {
 public:
  using Fn = typename Call::Fn;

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
    timing::Register(std::format("{} {}", Guarded ? "guard" : "hook", declaration.FullName()),
                     &Call::observer_time_);
    return *target;
  }

  // In OnShutdown, as entry::Hook::Forget.
  static void Forget() { Hook::Forget(); }
  [[nodiscard]] static memory::Address Target() { return Hook::Target(); }
  // The observer's time under "hook <Class>:<Function>", or "guard" for guarded calls.
  [[nodiscard]] static const timing::Timing& ObserverTime() { return Call::observer_time_; }

 private:
  using Hook = typename Call::Hook;
};

template <typename Declaration, auto Observe, typename R, bool After, bool Guarded, auto AfterGuard,
          typename... P>
struct DirectNativeCall {
  static_assert(!After || std::is_void_v<R>);
  using Fn = typename Reflected<R>::Raw (*)(typename Reflected<P>::Raw...);

  // The return type is spelled out: MSVC refuses a deduced one in the Hook alias below, which
  // names &Typed before the class is complete.
  static std::invoke_result_t<decltype(Observe), P...> Typed(typename Reflected<P>::Raw... raw) {
    const timing::Scope scope(observer_time_);
    return Observe(Reflected<P>::FromRaw(raw)...);
  }
  // Native snapshot guards have a separate budget from hot observers
  // (docs/standards/performance.md).
  static inline timing::Timing observer_time_{Guarded ? std::chrono::milliseconds(2)
                                                      : std::chrono::microseconds(10)};
  using Completion = std::conditional_t<AfterGuard == nullptr, std::type_identity<void>,
                                        std::invoke_result<decltype(AfterGuard), P...>>;
  static typename Completion::type Completed(typename Reflected<P>::Raw... raw) {
    if constexpr (AfterGuard != nullptr) return AfterGuard(Reflected<P>::FromRaw(raw)...);
  }
  using Hook =
      entry::Hook<Fn, &Typed, After, Guarded, AfterGuard == nullptr ? nullptr : &Completed>;
};

template <typename Declaration, auto Observe, typename... P>
struct NativeMemberNameCall {
  // MS x64: self in rcx, a pointer to the FName slot in rdx (also returned in rax), then
  // the declared parameters. Checked on GetMemoryResidueName (research/restorations.md).
  using Fn = void* (*)(void* self, void* result, typename Reflected<P>::Raw...);

  static std::invoke_result_t<decltype(Observe), FName, Object, P...> Typed(
      void* result, void* self, void* /*slot*/, typename Reflected<P>::Raw... raw) {
    const timing::Scope scope(observer_time_);
    return Observe(Element<FName>::Read(memory::AddressOf(result)),
                   Reflected<Object>::FromRaw(self), Reflected<P>::FromRaw(raw)...);
  }

  static inline timing::Timing observer_time_{std::chrono::microseconds(10)};
  using Hook = entry::Hook<Fn, &Typed, true>;
};

// A member function's rewriting observer: Observe(Object self, A&... args) on typed copies,
// written back to the raw arguments the original gets; Completed(Object self, A... args) after it.
template <auto Observe, auto Completed, typename R, typename... P>
struct RewritingNativeCall {
  using Fn = typename Reflected<R>::Raw (*)(typename Reflected<P>::Raw...);

  static Result<void> Typed(typename Reflected<P>::Raw&... raw) {
    const timing::Scope scope(observer_time_);
    return Rewrite(raw...);
  }
  // Observe on typed copies of `raw`, written back to it, untimed.
  static Result<void> Rewrite(typename Reflected<P>::Raw&... raw) {
    std::tuple<P...> typed{Reflected<P>::FromRaw(raw)...};
    if constexpr (std::is_void_v<std::invoke_result_t<decltype(Observe), P&...>>) {
      std::apply(Observe, typed);
    } else {
      const Result<void> observed = std::apply(Observe, typed);
      if (!observed) return observed;
    }
    [&]<std::size_t... I>(std::index_sequence<I...>) {
      ((raw = Reflected<P>::ToRaw(std::get<I>(typed))), ...);
    }(std::index_sequence_for<P...>{});
    return {};
  }
  static void Done(typename Reflected<P>::Raw... raw) {
    if constexpr (Completed != nullptr) Completed(Reflected<P>::FromRaw(raw)...);
  }

  static inline timing::Timing observer_time_{std::chrono::microseconds(10)};
  using Hook = entry::RewriteHook<Fn, &Typed, Completed == nullptr ? nullptr : &Done>;
};

}  // namespace detail

// A member function's hook whose observer may change its arguments (entry::RewriteHook):
// Observe(Object self, A&... args), then the original with them, then Completed(self, args...)
// with the game's own.
template <typename Declaration, auto Observe, auto Completed = nullptr>
class RewritingNativeHook;

template <typename R, typename... A, auto Observe, auto Completed>
class RewritingNativeHook<MemberFunction<R(A...)>, Observe, Completed>
    : public detail::NativeHookOn<
          MemberFunction<R(A...)>,
          detail::RewritingNativeCall<Observe, Completed, R, Object, A...>> {
 public:
  // The detour's own conversions and observers on raw arguments, without the original and outside
  // ObserverTime: Rewrite(raw&...) then Done(raw...), for a benchmark that times them itself.
  using Observers = detail::RewritingNativeCall<Observe, Completed, R, Object, A...>;
};

// One type per hook, as entry::Hook: Observe runs on the calling thread and returns nothing or a
// Result. After observes a void implementation on return, with its out arguments still
// available. The implementation runs once unless a guarded void call is deferred or rejected.
// The boundary logs observer errors.
template <typename Declaration, auto Observe, bool After = false, bool Guarded = false,
          auto AfterGuard = nullptr>
class NativeHook;

// A static function's: Observe(A...).
template <typename R, typename... A, auto Observe, bool After, bool Guarded, auto AfterGuard>
class NativeHook<StaticFunction<R(A...)>, Observe, After, Guarded, AfterGuard>
    : public detail::NativeHookOn<StaticFunction<R(A...)>,
                                  detail::DirectNativeCall<StaticFunction<R(A...)>, Observe, R,
                                                           After, Guarded, AfterGuard, A...>,
                                  Guarded> {
 public:
  // The detour's observer on raw arguments, without the original and inside ObserverTime:
  // Typed(raw...), for a benchmark of the observer alone.
  using Observers = detail::DirectNativeCall<StaticFunction<R(A...)>, Observe, R, After, Guarded,
                                             AfterGuard, A...>;
};

// A member function's: Observe(Object self, A...), `self` the object it was called on (`this`,
// which the x64 convention passes first).
template <typename R, typename... A, auto Observe, bool After>
class NativeHook<MemberFunction<R(A...)>, Observe, After>
    : public detail::NativeHookOn<MemberFunction<R(A...)>,
                                  detail::DirectNativeCall<MemberFunction<R(A...)>, Observe, R,
                                                           After, false, nullptr, Object, A...>> {};

template <typename... A, auto Observe>
class NativeHook<MemberFunction<FName(A...)>, Observe, false>
    : public detail::NativeHookOn<
          MemberFunction<FName(A...)>,
          detail::NativeMemberNameCall<MemberFunction<FName(A...)>, Observe, A...>> {};

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_HOOK_H_
