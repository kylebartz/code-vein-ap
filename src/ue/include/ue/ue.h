// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The engine layer: names, objects and classes of UE 4.18 as this game lays them out
// (research/engine.md). Knows nothing about Code Vein; the addresses come from build/.
//
// Objects are read in place, without copies or locks, on the game thread (game_thread.h), where
// the engine doesn't move or free objects under us: the functions that walk the object array or
// call into the game take the GameThread token, and the handles they return are read there.
// Iteration skips objects the engine is still loading or destroying (the load guard): touching
// those from the game thread caused the co-op mod's "BitArrayIndex" assert.
#ifndef SRC_UE_INCLUDE_UE_UE_H_
#define SRC_UE_INCLUDE_UE_UE_H_

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "base/error.h"
#include "base/memory.h"
#include "ue/game_thread.h"

namespace cvap::ue {

// Handles to engine objects: a UObject* by type, empty for none. A Class or a Function is an
// Object, so it goes wherever an Object does; the other way needs a check (AsClass).
class Object {
 public:
  constexpr Object() = default;
  constexpr explicit Object(memory::Address address) : address_(address) {}

  [[nodiscard]] constexpr memory::Address Address() const { return address_; }
  constexpr explicit operator bool() const { return address_ != 0; }
  constexpr bool operator==(const Object&) const = default;

 private:
  memory::Address address_ = 0;
};
class Struct : public Object {  // UStruct: a class, a script struct or a function
  using Object::Object;
};
class Class : public Struct {
  using Struct::Struct;
};
class Function : public Struct {
  using Struct::Struct;
};
class Property : public Object {  // a UProperty: a field of a struct
  using Object::Object;
};
class Enum : public Object {
  using Object::Object;
};

// The C++ function a native function's exec thunk calls, found from the thunk (build/'s
// FindImplementation): "Class:Function", the thunk, and for a member function its class's vtable
// (0 for a static one); fails if build/ knows none for it.
using ImplementationFinder = Result<memory::Address> (*)(std::string_view function,
                                                         memory::Address thunk,
                                                         memory::Address vtable);

// The engine's globals, found by build/: set before anything else here is used.
struct Globals {
  memory::Address gnames = 0;         // FName::GetNames()'s static; null until the first name
  memory::Address guobjectarray = 0;  // the FUObjectArray
  int process_event_slot = 0;         // UObject::ProcessEvent's vtable slot
  ImplementationFinder find_implementation = nullptr;
};

// Sets the globals build/ found.
void SetGlobals(const Globals& globals);

// True once the engine has names and objects (it may not have ticked yet: game_thread.h).
[[nodiscard]] bool Started();

// UTF-16 text (an FString's, a wide name's) as UTF-8; an unpaired surrogate is kept as its own
// three bytes.
[[nodiscard]] std::string ToUtf8(std::u16string_view text);

// UTF-8 text (an Archipelago name) as UTF-16 for an FText; a byte that starts no valid sequence
// becomes U+FFFD.
[[nodiscard]] std::u16string ToUtf16(std::string_view text);

// The text of a name (an FName's ComparisonIndex and Number), "" if it can't be read. Wide names
// come back as UTF-8. A Number above 0 is appended as _<Number - 1>, as the engine does.
[[nodiscard]] std::string Name(int32_t index, int32_t number = 0);

// What an object is.
[[nodiscard]] Class ClassOf(Object object);
[[nodiscard]] std::string ObjectName(Object object);  // NamePrivate
[[nodiscard]] std::string ClassName(Object object);   // its class's name
[[nodiscard]] std::string Path(Object object);        // outer.outer:name as the engine prints
[[nodiscard]] Object Outer(Object object);

// The load guard: true for an object the engine is still building or tearing down.
[[nodiscard]] bool Busy(Object object, int32_t internal_flags);

// The object array, for ForEachObject: how many slots it has, and the object in slot `index` (its
// item's internal flags in `internal_flags` if given).
namespace detail {
[[nodiscard]] int ObjectCount();
[[nodiscard]] Object ObjectAt(int index, int32_t* internal_flags = nullptr);
void CountWalk();
inline constexpr int kPrefetchAhead = 16;  // 16, 32 and 64 measured the same in the game
}  // namespace detail

// How many times ForEachObject has started a walk of the object array since the DLL loaded: the
// in-game suites check that finding an object doesn't walk it (docs/standards/performance.md).
[[nodiscard]] uint64_t ObjectWalks();

// An object's slot in the object array (UObjectBase::InternalIndex).
[[nodiscard]] int ObjectIndex(Object object);

// `object`, seen earlier in slot `index`, if the slot still holds it and the load guard lets it
// through; otherwise empty, as the engine may have destroyed it since (and its memory isn't read).
[[nodiscard]] Object StillAt(GameThread game_thread, int index, Object object);

// The object at `address` if it is a live object: its slot, read guarded since the address may
// not hold an object at all, holds it and the load guard lets it through. Empty otherwise.
[[nodiscard]] Object LiveObject(GameThread game_thread, memory::Address address);

// The first actor of `level` (a ULevel) that `match` accepts, from its Actors array read in place:
// no walk of the object array, and at most `max_actors` entries. The array is checked first (a
// readable header, 0 <= Num <= Max <= max_actors, its data readable); null entries are skipped,
// and so is any entry that isn't a live object (LiveObject) whose outer is `level`. Fails if the
// array isn't sane, so a wrong layout reads nothing past it.
[[nodiscard]] Result<Object> FindLevelActor(GameThread game_thread, Object level, int max_actors,
                                            const std::function<bool(Object)>& match);
// The number of entries in `level`'s actor array as FindLevelActor reads it, for a log; nothing
// if it can't be read.
[[nodiscard]] std::optional<int32_t> LevelActorCount(Object level);

// Calls fn(object) for every object the load guard lets through, in array order; fn returns false
// to stop. Returns the number of objects it left out.
template <typename Fn>
  requires std::is_invocable_r_v<bool, Fn&, Object>
int ForEachObject(GameThread game_thread, Fn fn) {
  game_thread.Check();
  detail::CountWalk();
  int skipped = 0;
  for (int i = 0, n = detail::ObjectCount(); i < n; ++i) {
    // Each object is a cache miss (about 67 ns, 33 ms over a level's 500,000); loading the one
    // kPrefetchAhead slots on while this one is read cut a walk by 40% in the game
    // (research/engine.md, "The mod's cost in the game").
    if (i + detail::kPrefetchAhead < n) {
      if (const Object ahead = detail::ObjectAt(i + detail::kPrefetchAhead)) {
        memory::Prefetch(ahead.Address());
      }
    }
    int32_t flags = 0;
    const Object object = detail::ObjectAt(i, &flags);
    if (!object) continue;
    if (Busy(object, flags)) {
      ++skipped;
      continue;
    }
    if (!fn(object)) break;
  }
  return skipped;
}

// Classes. A class is an object whose class is the class `Class`.
[[nodiscard]] bool IsClass(Object object);
[[nodiscard]] Class AsClass(Object object);    // the object as a Class, empty if it isn't one
[[nodiscard]] Struct AsStruct(Object object);  // a class or a script struct, else empty
[[nodiscard]] Enum AsEnum(Object object);      // an enum, else empty
[[nodiscard]] Class SuperClass(Struct structure);
[[nodiscard]] bool IsA(Object object, Class cls);   // its class is cls or derives from it
[[nodiscard]] bool IsDefaultObject(Object object);  // a class default object (Default__X)
[[nodiscard]] bool IsTemplate(Object object);       // Class default or archetype.
// By short name ("GameEngine"); empty if none.
[[nodiscard]] Class FindClass(GameThread game_thread, std::string_view name);
// The class's default object, read from the class (no walk); empty if it has none yet or the
// load guard leaves it out.
[[nodiscard]] Object DefaultObject(GameThread game_thread, Class cls);
// The first object that IsA cls and isn't a default object; empty if none.
[[nodiscard]] Object FindInstance(GameThread game_thread, Class cls);
// The engine object: the first GameEngine (or subclass) that isn't a default object; empty before
// the engine has made it.
[[nodiscard]] Object FindEngineObject(GameThread game_thread);
// The engine object whose Tick the game thread's hook is on (game_thread.cc), kept with its slot
// when it was hooked and given while the slot still holds it (StillAt): O(1), where
// FindEngineObject walks the object array. Empty before it is hooked, or if the engine is gone.
[[nodiscard]] Object Engine(GameThread game_thread);

// Reflection: a struct's (class's, function's) own fields, not its super's.
[[nodiscard]] int StructSize(Struct structure);       // PropertiesSize: a function's ParmsSize
[[nodiscard]] int StructAlignment(Struct structure);  // MinAlignment
struct PropertyInfo {
  Property field;
  std::string name;
  std::string type;  // the property's class: IntProperty, ObjectProperty, …
  int offset = 0;    // in the object, or in a function's parameters (a bool's: its byte)
  int size = 0;      // ElementSize
  int array_dim = 1;
  uint64_t flags = 0;    // EPropertyFlags (CPF_Parm 0x80, CPF_ReturnParm 0x400)
  uint8_t bit_mask = 0;  // a BoolProperty's bit in its byte (0xFF for a whole bool)
};

// A struct's own properties, or its own functions, in field order (not inherited ones).
[[nodiscard]] std::vector<PropertyInfo> Properties(Struct structure);
[[nodiscard]] std::vector<Function> Functions(Struct structure);

// One property as Properties describes it.
[[nodiscard]] PropertyInfo Describe(Property property);
// The property `name` of `structure`, own or inherited; nothing if there is none.
[[nodiscard]] std::optional<PropertyInfo> FindProperty(Struct structure, std::string_view name);
// Own or inherited; -1 if none.
[[nodiscard]] int PropertyOffset(Struct structure, std::string_view name);

// Functions. A UFunction's layout is not stock 4.18 (research/engine.md).
// "Class:Function", inherited ones too; empty if none.
[[nodiscard]] Function FindFunction(GameThread game_thread, std::string_view name);
struct FunctionInfo {
  uint32_t flags = 0;      // EFunctionFlags (FUNC_Native 0x400, FUNC_Static 0x2000)
  int parms_size = 0;      // the parameter block's size
  int return_offset = -1;  // the return value's offset in it, -1 without one
  // Func as stored: the exec thunk's stub (ProcessInternal's if not native).
  memory::Address func = 0;
  memory::Address native = 0;  // a native function's exec thunk, its jmp stubs followed; else 0
};

// Reads what `function` is from the game.
[[nodiscard]] FunctionInfo ReadFunctionInfo(Function function);

// The C++ function the exec thunk of `function` (native, named "Class:Function") calls, which is
// where a hook sees every call: from C++, from Blueprints and through ProcessEvent
// (research/engine.md, "Hooking a native function"). A member function's thunk calls it through
// the vtable of the object it is called on: `self` is an object of the class whose implementation
// is wanted (its default object), empty for a static function. Fails if the function isn't native
// or build/ has no pattern for its thunk.
[[nodiscard]] Result<memory::Address> FindImplementation(Function function, std::string_view name,
                                                         Object self = {});

// An enum's names and values.
struct EnumValue {
  std::string name;  // as stored: "EAppNetworkMode::Online" for an enum class
  int64_t value = 0;
};

// `enumeration`'s names and values, in the order the engine stores them.
[[nodiscard]] std::vector<EnumValue> EnumValues(Enum enumeration);

// A function's parameter block: its parameters at their offsets, and the return value after a
// call. Values are set and read by parameter name.
class Params {
 public:
  // A zeroed parameter block for `function`.
  explicit Params(ue::Function function);

  // Sets a parameter: fails if the function has none of that name or it is smaller than T.
  template <memory::Readable T>
  [[nodiscard]] Result<void> Set(std::string_view parameter, const T& value) {
    const Result<std::span<std::byte>> slot = ParameterBytes(parameter, sizeof(T));
    if (!slot) return std::unexpected(slot.error());
    std::memcpy(slot->data(), &value, sizeof(T));
    return {};
  }

  // The return value: fails if the function returns nothing. A bool is its byte, not zero.
  template <memory::Readable T>
  [[nodiscard]] Result<T> ReturnValue() const {
    const Result<std::span<const std::byte>> slot = ReturnBytes(sizeof(T));
    if (!slot) return std::unexpected(slot.error());
    if constexpr (std::is_same_v<T, bool>) {
      return slot->front() != std::byte{0};
    } else {
      T value{};
      std::memcpy(&value, slot->data(), sizeof(T));
      return value;
    }
  }

  // Inside the class, Function names this accessor, so the type is spelled ue::Function.
  [[nodiscard]] ue::Function Function() const { return function_; }
  [[nodiscard]] std::span<std::byte> Bytes() { return bytes_; }

 private:
  // The `size` bytes of `parameter`, or of the return value; fail as Set and ReturnValue do.
  [[nodiscard]] Result<std::span<std::byte>> ParameterBytes(std::string_view parameter,
                                                            std::size_t size);
  [[nodiscard]] Result<std::span<const std::byte>> ReturnBytes(std::size_t size) const;

  ue::Function function_;
  FunctionInfo info_;
  std::vector<std::byte> bytes_;
};

// Calls the parameters' function through the object's ProcessEvent, as Blueprints do; the return
// value goes into the parameters. A static function is called on its class's default object.
void Call(GameThread game_thread, Object object, Params& params);

// The function a chain of 5-byte jmp stubs (Denuvo's, at original function addresses) leads to.
// A hooked function starts with a jmp too: follow before hooking, not after.
[[nodiscard]] memory::Address FollowJmps(memory::Address address);

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_UE_H_
