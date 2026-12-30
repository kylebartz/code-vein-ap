// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/ue.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/error.h"
#include "base/memory.h"
#include "ue/containers.h"
#include "ue/game_thread.h"

namespace cvap::ue {

namespace {

using memory::Address;
using memory::Read;

// Layouts, stock UE 4.18 and checked in the live game (research/engine.md).
constexpr int kNamesPerChunk = 16384;
constexpr std::size_t kNamesNumElements = 0x400;
constexpr std::size_t kNameEntryText = 0x10;
constexpr std::size_t kObjObjects = 0x10;
constexpr std::size_t kObjNum = 0x1C;
constexpr std::size_t kObjItemSize = 0x18;
constexpr std::size_t kObjItemFlags = 8;
constexpr std::size_t kObjectFlags = 0x08;
constexpr std::size_t kObjectIndex = 0x0C;  // InternalIndex
constexpr std::size_t kObjectClass = 0x10;
constexpr std::size_t kObjectName = 0x18;
constexpr std::size_t kObjectOuter = 0x20;
constexpr std::size_t kFieldNext = 0x28;
constexpr std::size_t kStructSuper = 0x30;
constexpr std::size_t kStructChildren = 0x38;
constexpr std::size_t kStructPropertiesSize = 0x40;
constexpr std::size_t kStructMinAlignment = 0x44;
constexpr std::size_t kPropertyArrayDim = 0x30;
constexpr std::size_t kPropertyElementSize = 0x34;
constexpr std::size_t kPropertyFlags = 0x38;
constexpr std::size_t kPropertyOffset = 0x44;
constexpr std::size_t kBoolByteOffset = 0x71;
constexpr std::size_t kBoolFieldMask = 0x73;
constexpr std::size_t kEnumNames = 0x40;  // TArray<TPair<FName, int64>>
// UClass::ClassDefaultObject: found in the live game, where all 4,255 classes with a default
// object held it there and the 6 without held null (research/engine.md, "Reflection layouts").
constexpr std::size_t kClassDefaultObject = 0xF8;
// ULevel::Actors, the level's TArray<AActor*>, which reflection doesn't list: at +0xA0 in
// Dumper-7's SDK of Steam 1.53.93354 (Engine_classes.hpp, ULevel, "not auto-generated"). Not yet
// confirmed in the live game: the bosses suite compares a lookup through it with a walk (#121), and
// FindLevelActor checks the array before it reads an entry.
constexpr std::size_t kLevelActors = 0xA0;
// UFunction, not stock: found with tools/frida/inspect.js and checked against known signatures.
constexpr std::size_t kFunctionFlags = 0x88;
constexpr std::size_t kFunctionParmsSize = 0x8E;
constexpr std::size_t kFunctionReturnOffset = 0x90;
constexpr std::size_t kFunctionNative = 0xB0;

// EFunctionFlags and EPropertyFlags (4.18).
constexpr uint32_t kFuncNative = 0x400;
constexpr uint64_t kCpfParm = 0x80;

// EObjectFlags and EInternalObjectFlags (4.18) of objects being loaded or destroyed: the co-op
// mod's load guard (research/prior-art.md).
constexpr int32_t kRfClassDefaultObject = 0x10;
constexpr int32_t kRfArchetypeObject = 0x20;  // UE 4.18 EObjectFlags, RF_ArchetypeObject.
constexpr int32_t kRfBusy = 0x200 | 0x400 | 0x1000 | 0x2000 | 0x8000 | 0x10000;
// NeedInitialization NeedLoad NeedPostLoad NeedPostLoadSubobjects BeginDestroyed FinishDestroyed
constexpr int32_t kIfBusy = (1 << 26) | (1 << 27) | (1 << 28) | (1 << 29);
// Async AsyncLoading Unreachable PendingKill

Globals g;

Address NamesArray() { return g.gnames != 0 ? Read<Address>(g.gnames) : 0; }

struct CodePoint {
  char32_t code_point;
  std::size_t length;  // bytes
};

// A multibyte sequence's length and the smallest code point it may hold, from its lead byte; none
// for a byte that starts no sequence or only an overlong one (the Unicode Standard, chapter 3,
// "UTF-8", table 3-7).
struct Form {
  std::size_t length;
  char32_t smallest;
};

std::optional<Form> FormOf(unsigned char lead) {
  if (lead < 0xC2 || lead > 0xF4) return std::nullopt;
  if (lead < 0xE0) return Form{.length = 2, .smallest = 0x80};
  if (lead < 0xF0) return Form{.length = 3, .smallest = 0x800};
  return Form{.length = 4, .smallest = 0x10000};
}

// The code point `text` starts with, if it is a valid UTF-8 sequence: no overlong form, surrogate
// or value past U+10FFFF.
std::optional<CodePoint> DecodeUtf8(std::string_view text) {
  const auto lead = static_cast<unsigned char>(text.front());
  if (lead < 0x80) return CodePoint{.code_point = lead, .length = 1};
  const auto form = FormOf(lead);
  if (!form || text.size() < form->length) return std::nullopt;

  char32_t c = lead & (0x7FU >> form->length);
  for (std::size_t k = 1; k < form->length; ++k) {
    const auto next = static_cast<unsigned char>(text[k]);
    if ((next & 0xC0U) != 0x80) return std::nullopt;
    c = (c << 6U) | (next & 0x3FU);
  }
  if (c < form->smallest || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return std::nullopt;
  return CodePoint{.code_point = c, .length = form->length};
}

}  // namespace

std::string ToUtf8(std::u16string_view text) {
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    char32_t c = text[i];
    if (c >= 0xD800 && c < 0xDC00 && i + 1 < text.size() && text[i + 1] >= 0xDC00 &&
        text[i + 1] < 0xE000) {
      c = 0x10000 + ((c - 0xD800) << 10) + (text[++i] - 0xDC00);
    }

    if (c < 0x80) {
      out += static_cast<char>(c);
    } else if (c < 0x800) {
      out += static_cast<char>(0xC0 | (c >> 6));
      out += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      out += static_cast<char>(0xE0 | (c >> 12));
      out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (c >> 18));
      out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (c & 0x3F));
    }
  }
  return out;
}

std::u16string ToUtf16(std::string_view text) {
  std::u16string out;
  for (std::size_t i = 0; i < text.size();) {
    const auto decoded = DecodeUtf8(text.substr(i));
    if (!decoded) {
      out += u'\uFFFD';
      ++i;
      continue;
    }

    const char32_t c = decoded->code_point;
    if (c < 0x10000) {
      out += static_cast<char16_t>(c);
    } else {
      out += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10));
      out += static_cast<char16_t>(0xDC00 + ((c - 0x10000) & 0x3FF));
    }
    i += decoded->length;
  }
  return out;
}

namespace {

// An index scaled to a byte offset: index * size.
Address Scaled(int index, std::size_t size) { return static_cast<std::size_t>(index) * size; }

template <typename Handle>
Handle ReadHandle(Address address) {
  return Handle(Read<Address>(address));
}

}  // namespace

void SetGlobals(const Globals& globals) { g = globals; }

bool Started() {
  return NamesArray() != 0 && g.guobjectarray != 0 && Read<int>(g.guobjectarray + kObjNum) > 0;
}

// The name pool's entry for `index`, or 0.
static Address NameEntry(int32_t index) {
  const Address names = NamesArray();
  if (names == 0 || index < 0 || index >= Read<int>(names + kNamesNumElements)) return 0;
  const auto chunk = Read<Address>(names + Scaled(index / kNamesPerChunk, 8));
  return chunk != 0 ? Read<Address>(chunk + Scaled(index % kNamesPerChunk, 8)) : 0;
}

std::string Name(int32_t index, int32_t number) {
  const Address entry = NameEntry(index);
  if (entry == 0) return {};

  std::string out = (Read<int32_t>(entry) & 1) != 0
                        ? ToUtf8(memory::ReadU16string(entry + kNameEntryText))
                        : memory::ReadString(entry + kNameEntryText);

  if (number > 0) out += "_" + std::to_string(number - 1);
  return out;
}

Object Outer(Object object) {
  return object ? ReadHandle<Object>(object.Address() + kObjectOuter) : Object();
}

Class ClassOf(Object object) {
  return object ? ReadHandle<Class>(object.Address() + kObjectClass) : Class();
}

FName NameOf(Object object) {
  if (!object) return {};
  return {.index = Read<int32_t>(object.Address() + kObjectName),
          .number = Read<int32_t>(object.Address() + kObjectName + 4)};
}

// The entry's text against `base`, one character at a time: a difference, or the entry's NUL
// against a character of `base`, ends the read there.
template <typename Char>
static bool EntryTextIs(Address chars, std::string_view base) {
  for (std::size_t i = 0; i < base.size(); ++i) {
    if (Read<Char>(chars + (i * sizeof(Char))) !=
        static_cast<Char>(static_cast<unsigned char>(base[i]))) {
      return false;
    }
  }
  return Read<Char>(chars + (base.size() * sizeof(Char))) == Char{0};
}

std::optional<bool> NameIs(FName name, std::string_view text) {
  const Address entry = NameEntry(name.index);
  if (entry == 0) return std::nullopt;
  std::string_view base = text;
  if (name.number > 0) {
    const std::string suffix = std::to_string(name.number - 1);  // short: no allocation
    if (base.size() <= suffix.size() || !base.ends_with(suffix) ||
        base[base.size() - suffix.size() - 1] != '_') {
      return false;
    }
    base.remove_suffix(suffix.size() + 1);
  }
  const bool wide = (Read<int32_t>(entry) & 1) != 0;
  const auto non_ascii = [](char c) { return (static_cast<unsigned char>(c) & 0x80U) != 0; };
  if (wide && std::ranges::any_of(base, non_ascii)) {
    return Name(name.index, name.number) == text;  // UTF-8 against UTF-16: convert
  }
  return wide ? EntryTextIs<char16_t>(entry + kNameEntryText, base)
              : EntryTextIs<char>(entry + kNameEntryText, base);
}

std::string ObjectName(Object object) {
  if (!object) return "None";
  return Name(Read<int32_t>(object.Address() + kObjectName),
              Read<int32_t>(object.Address() + kObjectName + 4));
}

std::string ClassName(Object object) { return ObjectName(ClassOf(object)); }

// NOLINTNEXTLINE(misc-no-recursion) -- as deep as the chain of outers, a few levels
std::string Path(Object object) {
  if (!object) return "None";
  // As UObjectBaseUtility::GetPathName: the outer's path, then ':' if the outer is not a package
  // but its own outer is (a subobject of a top-level object), else '.'.
  const Object parent = Outer(object);
  if (!parent) return ObjectName(object);
  const Object grandparent = Outer(parent);
  const bool subobject =
      ClassName(parent) != "Package" && grandparent && ClassName(grandparent) == "Package";
  return Path(parent) + (subobject ? ":" : ".") + ObjectName(object);
}

namespace {
std::atomic<uint64_t> object_walks{0};
}  // namespace

void detail::CountWalk() { object_walks.fetch_add(1, std::memory_order_relaxed); }
uint64_t ObjectWalks() { return object_walks.load(std::memory_order_relaxed); }

int detail::ObjectCount() {
  return g.guobjectarray != 0 ? Read<int>(g.guobjectarray + kObjNum) : 0;
}

Object detail::ObjectAt(int index, int32_t* internal_flags) {
  if (index < 0 || index >= ObjectCount()) return {};
  const auto items = Read<Address>(g.guobjectarray + kObjObjects);
  const Address item = items + Scaled(index, kObjItemSize);
  if (internal_flags != nullptr) *internal_flags = Read<int32_t>(item + kObjItemFlags);
  return ReadHandle<Object>(item);
}

bool Busy(Object object, int32_t internal_flags) {
  return (internal_flags & kIfBusy) != 0 ||
         (Read<int32_t>(object.Address() + kObjectFlags) & kRfBusy) != 0;
}

int ObjectIndex(Object object) { return Read<int32_t>(object.Address() + kObjectIndex); }

Object LiveObject(GameThread game_thread, Address address) {
  if (address == 0) return {};
  const std::optional<int32_t> index = memory::TryRead<int32_t>(address + kObjectIndex);
  if (!index) return {};
  return StillAt(game_thread, *index, Object(address));
}

Result<Object> FindLevelActor(GameThread game_thread, Object level, int max_actors,
                              const std::function<bool(Object)>& match) {
  game_thread.Check();
  if (!level) return Fail("no level");
  const Address actors = level.Address() + kLevelActors;
  const auto data = memory::TryRead<Address>(actors + layout::kArrayData);
  const auto num = memory::TryRead<int32_t>(actors + layout::kArrayNum);
  const auto max = memory::TryRead<int32_t>(actors + layout::kArrayMax);
  if (!data || !num || !max) return Fail("the level's actor array can't be read");
  if (*num < 0 || *num > *max || *max > max_actors || (*num > 0 && *data == 0)) {
    return Fail(std::format("the level's actor array isn't sane: {} of {} (at most {})", *num, *max,
                            max_actors));
  }
  const std::size_t bytes = static_cast<std::size_t>(*num) * sizeof(Address);
  if (*num > 0 && memory::CheckedView(*data, bytes).size() != bytes) {
    return Fail("the level's actor array's data can't be read");
  }
  for (int i = 0; i < *num; ++i) {
    const Object actor = LiveObject(game_thread, Read<Address>(*data + Scaled(i, sizeof(Address))));
    if (!actor || Outer(actor) != level) continue;
    if (match(actor)) return actor;
  }
  return Object();
}

std::optional<int32_t> LevelActorCount(Object level) {
  if (!level) return std::nullopt;
  return memory::TryRead<int32_t>(level.Address() + kLevelActors + layout::kArrayNum);
}

Object StillAt(GameThread game_thread, int index, Object object) {
  game_thread.Check();
  if (!object) return {};
  int32_t flags = 0;
  // The slot is read, not the object: an object the engine destroyed may be freed memory.
  if (detail::ObjectAt(index, &flags) != object || Busy(object, flags)) return {};
  return object;
}

namespace {

// The class `Class`: the one object that is its own class, reached from any object in at most
// three steps (object, its class, the class of that).
Class ClassClass() {
  Class c = ClassOf(detail::ObjectAt(0));
  for (int i = 0; i < 3 && c && ClassOf(c) != c; ++i) c = ClassOf(c);
  return c && ClassOf(c) == c ? c : Class();
}

}  // namespace

bool IsClass(Object object) {
  // Blueprint classes are BlueprintGeneratedClass objects, which derive from Class.
  const Class cls = ClassClass();
  return cls && IsA(object, cls);
}

Class AsClass(Object object) { return IsClass(object) ? Class(object.Address()) : Class(); }

Struct AsStruct(Object object) {
  const std::string kind = ClassName(object);
  const bool is_struct = IsClass(object) || kind == "ScriptStruct" || kind == "UserDefinedStruct";
  return is_struct ? Struct(object.Address()) : Struct();
}

Enum AsEnum(Object object) {
  const std::string kind = ClassName(object);
  return kind == "Enum" || kind == "UserDefinedEnum" ? Enum(object.Address()) : Enum();
}

Class SuperClass(Struct structure) {
  return structure ? ReadHandle<Class>(structure.Address() + kStructSuper) : Class();
}

bool IsA(Object object, Class cls) {
  for (Class c = ClassOf(object); c; c = SuperClass(c)) {
    if (c == cls) return true;
  }
  return false;
}

Class FindClass(GameThread game_thread, std::string_view name) {
  Class found;
  ForEachObject(game_thread, [&](Object object) {
    if (IsClass(object) && ObjectName(object) == name) found = Class(object.Address());
    return !found;
  });
  return found;
}

bool IsDefaultObject(Object object) {
  return object && (Read<int32_t>(object.Address() + kObjectFlags) & kRfClassDefaultObject) != 0;
}

bool IsTemplate(Object object) {
  return object && (Read<int32_t>(object.Address() + kObjectFlags) &
                    (kRfClassDefaultObject | kRfArchetypeObject)) != 0;
}

Object DefaultObject(GameThread game_thread, Class cls) {
  if (!cls) return {};
  const auto found = ReadHandle<Object>(cls.Address() + kClassDefaultObject);
  if (!found || ClassOf(found) != cls || !IsDefaultObject(found)) return {};
  return StillAt(game_thread, ObjectIndex(found), found);  // the load guard, as a walk has it
}

Object FindInstance(GameThread game_thread, Class cls) {
  Object found;
  ForEachObject(game_thread, [&](Object object) {
    if (!IsDefaultObject(object) && IsA(object, cls)) found = object;
    return !found;
  });
  return found;
}

Object FindEngineObject(GameThread game_thread) {
  const Class game_engine = FindClass(game_thread, "GameEngine");
  if (!game_engine) return {};

  Object engine;
  ForEachObject(game_thread, [&](Object object) {
    if (!IsClass(object) && !IsDefaultObject(object) && IsA(object, game_engine)) {
      engine = object;
    }
    return !engine;
  });
  return engine;
}

namespace {

bool IsProperty(Object field) {
  const std::string type = ClassName(field);
  return type.size() > 8 && type.ends_with("Property");
}

bool IsFunction(Object field) {
  const std::string type = ClassName(field);
  return type == "Function" || type == "DelegateFunction";
}

// A struct's own fields, in order.
template <typename Fn>
void ForEachField(Struct structure, Fn fn) {
  for (auto f = ReadHandle<Object>(structure.Address() + kStructChildren); f;
       f = ReadHandle<Object>(f.Address() + kFieldNext)) {
    fn(f);
  }
}

}  // namespace

int StructSize(Struct structure) {
  return Read<int32_t>(structure.Address() + kStructPropertiesSize);
}
int StructAlignment(Struct structure) {
  return Read<int32_t>(structure.Address() + kStructMinAlignment);
}

PropertyInfo Describe(Property property) {
  const Address at = property.Address();
  PropertyInfo p{.field = property,
                 .name = ObjectName(property),
                 .type = ClassName(property),
                 .offset = Read<int32_t>(at + kPropertyOffset),
                 .size = Read<int32_t>(at + kPropertyElementSize),
                 .array_dim = Read<int32_t>(at + kPropertyArrayDim),
                 .flags = Read<uint64_t>(at + kPropertyFlags)};

  if (p.type == "BoolProperty") {
    p.offset += Read<uint8_t>(at + kBoolByteOffset);
    p.bit_mask = Read<uint8_t>(at + kBoolFieldMask);
  }
  return p;
}

std::vector<PropertyInfo> Properties(Struct structure) {
  std::vector<PropertyInfo> out;
  ForEachField(structure, [&](Object f) {
    if (IsProperty(f)) out.push_back(Describe(Property(f.Address())));
  });
  return out;
}

std::vector<Function> Functions(Struct structure) {
  std::vector<Function> out;
  ForEachField(structure, [&](Object f) {
    if (IsFunction(f)) out.emplace_back(f.Address());
  });
  return out;
}

std::vector<EnumValue> EnumValues(Enum enumeration) {
  std::vector<EnumValue> out;
  const auto data = Read<Address>(enumeration.Address() + kEnumNames);
  const int count = Read<int32_t>(enumeration.Address() + kEnumNames + 8);

  for (int i = 0; data != 0 && i < count; ++i) {
    const Address pair = data + Scaled(i, 16);
    out.push_back({.name = Name(Read<int32_t>(pair), Read<int32_t>(pair + 4)),
                   .value = Read<int64_t>(pair + 8)});
  }
  return out;
}

std::optional<PropertyInfo> FindProperty(Struct structure, std::string_view name) {
  for (Struct s = structure; s; s = SuperClass(s)) {
    for (PropertyInfo& p : Properties(s)) {
      if (p.name == name) return std::move(p);
    }
  }
  return std::nullopt;
}

int PropertyOffset(Struct structure, std::string_view name) {
  // Not through FindProperty: MSVC (/O2, ASan) read an empty optional's offset before choosing
  // -1, which its library's poisoning of the empty storage reported as use-after-poison.
  for (Struct s = structure; s; s = SuperClass(s)) {
    for (const PropertyInfo& p : Properties(s)) {
      if (p.name == name) return p.offset;
    }
  }
  return -1;
}

Function FindFunction(GameThread game_thread, std::string_view name) {
  const std::size_t colon = name.find(':');
  if (colon == std::string_view::npos) return {};
  const std::string_view function = name.substr(colon + 1);

  for (Class c = FindClass(game_thread, name.substr(0, colon)); c; c = SuperClass(c)) {
    for (const Function f : Functions(c)) {
      if (ObjectName(f) == function) return f;
    }
  }
  return {};
}

FunctionInfo ReadFunctionInfo(Function function) {
  const Address at = function.Address();
  FunctionInfo info;
  info.flags = Read<uint32_t>(at + kFunctionFlags);
  info.parms_size = Read<uint16_t>(at + kFunctionParmsSize);
  const auto ret = Read<uint16_t>(at + kFunctionReturnOffset);
  info.return_offset = ret == 0xFFFF ? -1 : ret;
  info.func = Read<Address>(at + kFunctionNative);
  if (info.func != 0 && (info.flags & kFuncNative) != 0) info.native = FollowJmps(info.func);
  return info;
}

Result<Address> FindImplementation(Function function, std::string_view name, Object self) {
  const FunctionInfo info = ReadFunctionInfo(function);
  if (info.native == 0) return Fail(std::format("{} isn't a native function", name));
  if (g.find_implementation == nullptr) {
    return Fail(std::format("{}: no way to find implementations was given", name));
  }
  // A UObject starts with its vtable pointer, as any C++ object with virtual functions.
  const Address vtable = self ? Read<Address>(self.Address()) : 0;
  return g.find_implementation(name, info.native, vtable);
}

Params::Params(ue::Function function)
    : function_(function),
      info_(ReadFunctionInfo(function)),
      bytes_(static_cast<std::size_t>(info_.parms_size)) {}

Result<std::span<std::byte>> Params::ParameterBytes(std::string_view parameter, std::size_t size) {
  for (const PropertyInfo& p : Properties(function_)) {
    if (p.name != parameter || (p.flags & kCpfParm) == 0) continue;
    const auto offset = static_cast<std::size_t>(p.offset);
    if (std::cmp_less(p.size, size) || offset + size > bytes_.size()) {
      return Fail(std::format("{}'s parameter {} is {} bytes, not {}", ObjectName(function_),
                              parameter, p.size, size));
    }
    return std::span(bytes_).subspan(offset, size);
  }
  return Fail(std::format("{} has no parameter {}", ObjectName(function_), parameter));
}

Result<std::span<const std::byte>> Params::ReturnBytes(std::size_t size) const {
  const auto offset = static_cast<std::size_t>(info_.return_offset);
  if (info_.return_offset < 0 || offset + size > bytes_.size()) {
    return Fail(std::format("{} returns no value of {} bytes", ObjectName(function_), size));
  }
  return std::span(bytes_).subspan(offset, size);
}

void Call(GameThread game_thread, Object object, Params& params) {
  game_thread.Check();
  using ProcessEvent = void (*)(Address object, Address function, void* params);
  const auto vtable = Read<Address>(object.Address());
  const auto process_event =
      memory::Function<ProcessEvent>(Read<Address>(vtable + Scaled(g.process_event_slot, 8)));
  process_event(object.Address(), params.Function().Address(), params.Bytes().data());
}

Address FollowJmps(Address address) {
  for (int i = 0; i < 3 && Read<uint8_t>(address) == 0xE9; ++i) {
    address = address + 5 + static_cast<Address>(static_cast<intptr_t>(Read<int32_t>(address + 1)));
  }
  return address;
}

}  // namespace cvap::ue
