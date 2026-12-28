// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The entry boundary (docs/standards/entry-points.md): every call from the game or the host into
// the mod goes through one of these, which run the mod's logic and stop its failures here. A
// failure is logged once, or replied for a command; nothing thrown or returned crosses back.
//
// - Run(what, logic): the body of an entry function written by hand (OnInit, a thread's
//   function, the exception handler).
// - Command<Handle>: a command handler for host.OnCommand.
// - Hook<Fn, Observe>: a hook on a game function, whose detour runs Observe and the original.
// - RewriteHook<Fn, Observe, Completed>: the same, where Observe may change the arguments the
//   original gets.
#ifndef SRC_BASE_INCLUDE_BASE_ENTRY_H_
#define SRC_BASE_INCLUDE_BASE_ENTRY_H_

#include <atomic>
#include <exception>
#include <expected>
#include <format>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"

namespace cvap::entry {

namespace detail {

// "<what>: <message>" through the host's log.
void LogFailure(const char* what, const char* message) noexcept;

template <typename Fn>
using Returned = std::invoke_result_t<Fn&>;

}  // namespace detail

// Runs `logic`, which returns nothing or a Result, and logs its failure (an error or an exception)
// as "<what>: <message>". True if it succeeded.
template <typename Fn>
bool Run(const char* what, Fn&& logic) noexcept {
  try {
    if constexpr (std::is_void_v<detail::Returned<Fn>>) {
      std::forward<Fn>(logic)();
      return true;
    } else {
      const detail::Returned<Fn> result = std::forward<Fn>(logic)();
      if (result) return true;
      detail::LogFailure(what, result.error().message.c_str());
    }
  } catch (const std::exception& e) {
    detail::LogFailure(what, e.what());
  } catch (...) {
    detail::LogFailure(what, "an exception that isn't a std::exception");
  }
  return false;
}

// A handler for host.OnCommand around Handle(line, reply), which returns whether it knew the
// command. Its error is the reply: "error: <message>".
template <auto Handle>
bool Command(std::string_view line, const gml::mod::Reply& reply) noexcept {
  bool known = true;
  const bool ok = Run("command", [&]() -> Result<void> {
    const Result<bool> handled = Handle(line, reply);
    if (!handled) {
      reply.Text(std::format("error: {}\n", handled.error().message).c_str());
      return {};
    }
    known = *handled;
    return {};
  });
  if (!ok) reply.Text("error: the command failed (see `log`)\n");
  return known;
}

// A hook on the game function at a target address, of type Fn. Its detour runs
// Observe(args...) before the original, or after it with After. An after observer gets
// the original's result before the arguments when the function returns a value.
// The observer returns nothing or a Result. The original runs once and the detour returns its
// result, regardless of the observer's outcome. A guarded void call runs only when its guard
// returns a successful true. Its optional AfterGuard observes only calls that entered the
// original. One type per hook owns its state.
template <typename Fn, auto Observe, bool After = false, bool Guarded = false,
          auto AfterGuard = nullptr>
class Hook;

template <typename Ret, typename... Args, auto Observe, bool After, bool Guarded, auto AfterGuard>
class Hook<Ret (*)(Args...), Observe, After, Guarded, AfterGuard> {
 public:
  using Fn = Ret (*)(Args...);
  static_assert(AfterGuard == nullptr || Guarded);

  // Hooks `target` through the host (once: a second call is a no-op).
  [[nodiscard]] static Result<void> Install(const gml::mod::Host& host, memory::Address target) {
    if (target_ != 0) return {};
    if (!host.Hook<Fn>(memory::Pointer(target), &Detour, &original_)) {
      return Fail(std::format("hooking {:016X} failed", target));
    }
    target_ = target;
    return {};
  }

  // In OnShutdown: the host removes the hook after OnShutdown returns, as it does every hook the
  // mod leaves; it keeps the trampoline and the old copy of the mod mapped, so a call still in the
  // detour finishes. Until then the detour still runs.
  static void Forget() { target_ = 0; }

  [[nodiscard]] static memory::Address Target() { return target_; }

 private:
  // Guarded void calls skip the original if preparation fails.
  static Ret Detour(Args... args) noexcept {
    if constexpr (After && std::is_void_v<Ret>) {
      // std-exception: entry-points -- BuyItem sets its success outputs when the original returns.
      original_(args...);
      Run("hook", [&] { return Observe(args...); });
    } else if constexpr (After) {
      // std-exception: entry-points -- observing a return value requires the original to run first.
      const Ret result = original_(args...);
      Run("hook", [&] { return Observe(result, args...); });
      return result;
    } else if constexpr (Guarded) {
      static_assert(std::is_void_v<Ret>);
      bool enter = false;
      const bool prepared = Run("hook", [&]() -> Result<void> {
        const Result<bool> decision = Observe(args...);
        if (!decision) return std::unexpected(decision.error());
        enter = *decision;
        return {};
      });
      // std-exception: entry-points -- a character snapshot must wait for the binding to
      // be prepared, or the game's effects could be saved with stale receipt state; and one
      // replaced chest's award is withheld by a guard that can't fail (cv/grants.cc).
      if (prepared && enter) {
        original_(args...);
        if constexpr (AfterGuard != nullptr) {
          Run("hook completion", [&] { return AfterGuard(args...); });
        }
      }
    } else {
      Run("hook", [&] { return Observe(args...); });
      return original_(args...);
    }
  }

  static inline Fn original_ = nullptr;
  static inline std::atomic<memory::Address> target_{0};
};

// A hook whose observer may change the arguments the original runs with, for the one game call
// whose effect the mod replaces (research/pickups.md, "Award boundary"). Observe(Args&...) gets
// copies of the arguments; the original gets the copies if it succeeded, else the arguments as
// the game passed them. Completed(args...), if given, observes the game's arguments after the
// original returns. The original always runs once, and the detour returns its result.
template <typename Fn, auto Observe, auto Completed = nullptr>
class RewriteHook;

template <typename Ret, typename... Args, auto Observe, auto Completed>
class RewriteHook<Ret (*)(Args...), Observe, Completed> {
 public:
  using Fn = Ret (*)(Args...);

  // As Hook::Install.
  [[nodiscard]] static Result<void> Install(const gml::mod::Host& host, memory::Address target) {
    if (target_ != 0) return {};
    if (!host.Hook<Fn>(memory::Pointer(target), &Detour, &original_)) {
      return Fail(std::format("hooking {:016X} failed", target));
    }
    target_ = target;
    return {};
  }

  // As Hook::Forget.
  static void Forget() { target_ = 0; }

  [[nodiscard]] static memory::Address Target() { return target_; }

 private:
  static Ret Detour(Args... args) noexcept {
    std::tuple<Args...> changed{args...};
    const bool rewritten = Run("hook", [&] { return std::apply(Observe, changed); });
    // std-exception: entry-points -- the replaced award must reach the original with the
    // observer's arguments; a failed observer leaves the game's own.
    const auto call = [&] {
      return rewritten ? std::apply(original_, changed) : original_(args...);
    };
    if constexpr (std::is_void_v<Ret>) {
      call();
      Complete(args...);
    } else {
      const Ret result = call();
      Complete(args...);
      return result;
    }
  }

  static void Complete(Args... args) noexcept {
    if constexpr (Completed != nullptr) {
      Run("hook completion", [&] { return Completed(args...); });
    }
  }

  static inline Fn original_ = nullptr;
  static inline std::atomic<memory::Address> target_{0};
};

}  // namespace cvap::entry

#endif  // SRC_BASE_INCLUDE_BASE_ENTRY_H_
