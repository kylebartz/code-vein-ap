// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/declare.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/error.h"
#include "base/memory.h"
#include "base/timing.h"
#include "ue/containers.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::ue {

namespace {

using memory::Address;
using memory::Read;

// What a property holds, after UProperty's 0x70 bytes (stock UE 4.18, checked in the live game:
// research/engine.md, "Containers"): UArrayProperty::Inner, UMapProperty::KeyProp,
// USetProperty::ElementProp and UStructProperty::Struct at 0x70; UMapProperty::ValueProp at
// 0x78, then its FScriptMapLayout (ValueOffset 0x84, the set layout's Size 0x94);
// USetProperty's FScriptSetLayout at 0x78 (Size 0x84).
constexpr std::size_t kPropertyInner = 0x70;
constexpr std::size_t kMapValueProperty = 0x78;
constexpr std::size_t kMapValueOffset = 0x84;
constexpr std::size_t kMapElementSize = 0x94;
constexpr std::size_t kSetElementSize = 0x84;
// An enum property's UEnum: UEnumProperty's after its UnderlyingProp (at 0x70), UByteProperty's
// (a TEnumAsByte) at 0x70, null for a plain byte (stock 4.18, checked in the live game:
// research/engine.md, "Enums").
constexpr std::size_t kEnumPropertyEnum = 0x78;
constexpr std::size_t kBytePropertyEnum = 0x70;

// EFunctionFlags and EPropertyFlags (4.18).
constexpr uint32_t kFuncStatic = 0x2000;
constexpr uint64_t kCpfParm = 0x80;
constexpr uint64_t kCpfReturnParm = 0x400;

Property InnerAt(Property property, std::size_t offset) {
  return Property{Read<Address>(property.Address() + offset)};
}

}  // namespace

namespace detail {

Result<Shape> CheckProperty(Property property, std::string_view type, std::size_t size,
                            std::string_view declared) {
  if (!property) return Fail(std::format("no property, declared {}", declared));
  const PropertyInfo info = Describe(property);
  if (info.type != type) return Fail(std::format("is {}, declared {}", info.type, declared));
  if (std::cmp_not_equal(info.size, size)) {
    return Fail(std::format("is {} bytes, declared {} ({} bytes)", info.size, declared, size));
  }
  if (info.array_dim != 1) {
    return Fail(std::format("is an array of {}, declared one {}", info.array_dim, declared));
  }
  return Shape{.bit_mask = info.bit_mask, .stride = 0, .map = {}, .set = {}, .size = 0};
}

Result<void> CheckContainer(Property property, std::string_view type, std::size_t size,
                            std::string_view declared) {
  return CheckProperty(property, type, size, declared).transform([](const Shape&) {});
}

Error PartError(std::string_view declared, std::string_view part, const Error& error) {
  return {std::format("{}'s {} {}", declared, part, error.message)};
}

Error ParameterError(std::string_view name, const Error& error) {
  return {std::format("{} {}", name, error.message)};
}

Result<Shape> CheckStruct(Property property, std::string_view name) {
  const PropertyInfo info = Describe(property);
  if (info.type != "StructProperty") {
    return Fail(std::format("is {}, declared the struct {}", info.type, name));
  }
  const Struct structure = PropertyStruct(property);
  if (const std::string found = ObjectName(structure); found != name) {
    return Fail(std::format("is the struct {}, declared {}", found, name));
  }
  if (info.size != StructSize(structure)) {
    return Fail(std::format("is {} bytes, but its struct {} is {}", info.size, name,
                            StructSize(structure)));
  }
  return Shape{.bit_mask = 0xFF,
               .stride = 0,
               .map = {},
               .set = {},
               .size = static_cast<std::size_t>(info.size)};
}

Result<Shape> CheckEnum(Property property, std::string_view name, std::size_t size) {
  const PropertyInfo info = Describe(property);
  Object enumeration;
  std::size_t underlying_size = 0;
  if (info.type == "EnumProperty") {
    enumeration = Object(Read<Address>(property.Address() + kEnumPropertyEnum));
    const Property underlying = InnerAt(property, kPropertyInner);
    // One EnumProperty in the game has neither (research/engine.md, "Enums").
    if (!enumeration || !underlying) {
      return Fail(std::format("is an EnumProperty of no enum, declared {}", name));
    }
    underlying_size = static_cast<std::size_t>(Describe(underlying).size);
  } else if (info.type == "ByteProperty") {
    enumeration = Object(Read<Address>(property.Address() + kBytePropertyEnum));
    underlying_size = 1;
    if (!enumeration) return Fail(std::format("is a ByteProperty of no enum, declared {}", name));
  } else {
    return Fail(std::format("is {}, declared the enum {}", info.type, name));
  }

  if (const std::string found = ObjectName(enumeration); found != name) {
    return Fail(std::format("is the enum {}, declared {}", found, name));
  }
  if (underlying_size != size) {
    return Fail(std::format("is {} bytes, declared {} ({} bytes)", underlying_size, name, size));
  }
  if (info.array_dim != 1) {
    return Fail(std::format("is an array of {}, declared one {}", info.array_dim, name));
  }
  return Shape{};
}

Property ArrayInner(Property array) { return InnerAt(array, kPropertyInner); }
Property MapKey(Property map) { return InnerAt(map, kPropertyInner); }
Property MapValue(Property map) { return InnerAt(map, kMapValueProperty); }
Property SetElement(Property set) { return InnerAt(set, kPropertyInner); }

#ifdef CVAP_DEV
// These fields hold whole values, never packed bits. Widen before multiplying
// the reflected array length so invalid metadata cannot wrap into range.
static bool SeparateField(Struct owner, const PropertyInfo& value) {
  const auto parent = SuperClass(owner);
  const int start = parent ? StructSize(parent) : 0;
  const int64_t end = static_cast<int64_t>(value.offset) + value.size;
  if (start < 0 || value.offset < start || value.size <= 0 || end > StructSize(owner) ||
      value.offset % static_cast<int>(alignof(Address)) != 0) {
    return false;
  }
  return std::ranges::all_of(Properties(owner), [&](const PropertyInfo& other) {
    if (other.field == value.field) return true;
    if (other.array_dim < 1 || other.size < 1 || other.offset < 0) return false;
    const int64_t limit = other.offset + (static_cast<int64_t>(other.size) * other.array_dim);
    return other.offset >= end || limit <= value.offset;
  });
}

Result<void> CheckDirectField(Struct owner, Property field, const Bind* target) {
  const auto value = Describe(field);
  if (Outer(field) != owner || value.array_dim != 1 || !SeparateField(owner, value)) {
    return Fail("expected one non-overlapping field directly within its owner");
  }

  // Steam 1.53.93354, research/native-ui.md, "Direct item assignment".
  // CPF_IsPlainOldData or CPF_NoDestructor would skip text value operations.
  if (value.type == "TextProperty") {
    constexpr uint64_t kPlainOrNoDestructor = (1ULL << 30) | (1ULL << 36);
    if (target != nullptr || (value.flags & kPlainOrNoDestructor) != 0) {
      return Fail("expected a text field with owned copy and destruction");
    }
    return {};
  }

  if (target == nullptr || !target->Type()) return Fail("missing field target type");
  // UObjectPropertyBase::PropertyClass follows UProperty, like
  // UStructProperty::Struct (CoreUObject_classes.hpp, same Steam SDK).
  if (value.type == "ObjectProperty" && target->TypeKind() == Bind::Kind::kClass &&
      Read<Address>(field.Address() + kPropertyInner) == target->Type().Address()) {
    return {};
  }
  if (value.type == "StructProperty" && target->TypeKind() == Bind::Kind::kStruct &&
      PropertyStruct(field) == target->Type()) {
    return {};
  }
  return Fail(std::format("expected the resolved {} as the field type", target->Name()));
}
#endif

Struct PropertyStruct(Property structure) {
  return Struct{Read<Address>(structure.Address() + kPropertyInner)};
}

MapLayout ReadMapLayout(Property map) {
  return {.value_offset = Read<uint32_t>(map.Address() + kMapValueOffset),
          .element_size = Read<uint32_t>(map.Address() + kMapElementSize)};
}

SetLayout ReadSetLayout(Property set) {
  return {.element_size = Read<uint32_t>(set.Address() + kSetElementSize)};
}

Result<FoundFunction> FindFunctionOf(Struct owner, std::string_view name, bool is_static) {
  FoundFunction found;
  for (Struct s = owner; s && !found.function; s = SuperClass(s)) {
    for (const Function f : Functions(s)) {
      if (ObjectName(f) == name) found.function = f;
    }
  }
  if (!found.function) return Fail("no such function");

  const bool found_static = (ReadFunctionInfo(found.function).flags & kFuncStatic) != 0;
  if (found_static != is_static) {
    return Fail(is_static ? "is a member function, declared static"
                          : "is static, declared a member function");
  }

  for (const PropertyInfo& p : Properties(found.function)) {
    if ((p.flags & kCpfParm) == 0) continue;
    Parameter parameter{
        .name = p.name, .property = p.field, .offset = static_cast<std::size_t>(p.offset)};
    if ((p.flags & kCpfReturnParm) != 0) {
      found.return_value = std::move(parameter);
    } else {
      found.parameters.push_back(std::move(parameter));
    }
  }
  return found;
}

std::vector<std::byte> CallWith(GameThread game_thread, Object object, Function function,
                                const std::function<void(std::span<std::byte>)>& encode) {
  Params params(function);
  encode(params.Bytes());
  Call(game_thread, object, params);
  return {params.Bytes().begin(), params.Bytes().end()};
}

}  // namespace detail

Result<Shape> Reflected<bool>::Check(Property property) {
  const PropertyInfo info = Describe(property);
  if (info.type != "BoolProperty") return Fail(std::format("is {}, declared bool", info.type));
  return Shape{.bit_mask = info.bit_mask, .stride = 0, .map = {}, .set = {}, .size = 0};
}

Member::Member(Bind& owner, std::string_view name) : owner_(owner), name_(name) {
  owner.members_.push_back(this);
}

void Member::UsesEnum(const EnumDeclaration& declaration) {
  std::vector<Declarations::UsedEnum>& enums = owner_.group_.enums_;
  for (const Declarations::UsedEnum& used : enums) {
    if (used.declaration == &declaration) return;
  }
  enums.push_back({.declaration = &declaration, .found = {}, .problems = {}});
}

std::string Member::FullName() const {
  return std::format("{}{}{}", owner_.Name(), IsFunction() ? ":" : ".", name_);
}

Bind::Bind(Declarations& group, std::string_view name, Kind kind)
    : group_(group), name_(name), kind_(kind) {
  group.binds_.push_back(this);
}

bool Bind::Is(Object object) const {
  return type_ && kind_ == Kind::kClass && IsA(object, Class(type_.Address()));
}

void Bind::SetOutcome(Struct type, Object default_object, std::string problem) {
  type_ = type;
  default_object_ = default_object;
  problem_ = std::move(problem);
}

void Declarations::SetEnumOutcome(std::size_t index, Enum found, std::string problems) {
  enums_.at(index).found = found;
  enums_.at(index).problems = std::move(problems);
}

Result<void> Declarations::Ready() const {
  if (failures_ < 0) {
    return Fail(
        std::format("{}: the declarations aren't resolved yet (the engine hasn't ticked)", name_));
  }
  if (failures_ > 0) {
    return Fail(std::format("{}: {} declaration{} didn't resolve (see the log)", name_, failures_,
                            failures_ == 1 ? "" : "s"));
  }
  return {};
}

namespace {

bool IsScriptStruct(Object object) {
  const std::string kind = ClassName(object);
  return kind == "ScriptStruct" || kind == "UserDefinedStruct";
}

// Whether an object is a class, a script struct, an enum or none of them depends only on its
// class: worked out for the first object of each class and kept, so the walk reads a name or a
// chain of supers once per class of objects (a few thousand), not once per object (about 500,000
// in a level).
class TypeKinds {
 public:
  enum class Kind : uint8_t { kNone, kClass, kStruct, kEnum };

  Kind Of(Object object) {
    const Address of = ClassOf(object).Address();
    if (of == last_class_) return last_kind_;
    auto [it, added] = kinds_.try_emplace(of, Kind::kNone);
    if (added) it->second = KindOf(object);
    last_class_ = of;
    last_kind_ = it->second;
    return last_kind_;
  }

 private:
  static Kind KindOf(Object object) {
    if (IsClass(object)) return Kind::kClass;
    if (IsScriptStruct(object)) return Kind::kStruct;
    return AsEnum(object) ? Kind::kEnum : Kind::kNone;
  }

  std::unordered_map<Address, Kind> kinds_;
  Address last_class_ = 0;  // objects of one class are often next to each other in the array
  Kind last_kind_ = Kind::kNone;
};

// Every bound type and used enum of `groups`, found in one pass over the object array, with a
// class's default object read from the class; the pass timed in `resolution`. Returns the enums
// found, by name.
std::map<std::string, Enum, std::less<>> FindTypes(GameThread game_thread,
                                                   std::span<Declarations* const> groups,
                                                   Resolution& resolution) {
  std::map<std::string, std::vector<Bind*>, std::less<>> wanted;
  std::map<std::string, Enum, std::less<>> enums;
  std::size_t remaining = 0;
  for (Declarations* group : groups) {
    remaining += group->Binds().size();
    for (Bind* bind : group->Binds()) {
      bind->SetOutcome({}, {}, {});
      wanted[std::string(bind->Name())].push_back(bind);
    }
    for (std::size_t i = 0; i < group->Enums().size(); ++i) {
      group->SetEnumOutcome(i, {}, {});
      enums.try_emplace(std::string(group->Enums()[i].declaration->name));
    }
  }

  // Bindings keep their first match of the right kind. Enums share one result by name.
  // Once all are set, later objects cannot change any result (research/engine.md, #89).
  remaining += enums.size();
  if (remaining == 0) return enums;

  const timing::Clock::time_point start = timing::Clock::now();
  TypeKinds kinds;
  ForEachObject(game_thread, [&](Object object) {
    ++resolution.objects;
    const TypeKinds::Kind kind = kinds.Of(object);
    if (kind == TypeKinds::Kind::kNone) return true;
    if (kind == TypeKinds::Kind::kEnum) {
      const auto it = enums.find(ObjectName(object));
      if (it != enums.end() && !it->second) {
        it->second = Enum(object.Address());
        --remaining;
      }
      return remaining != 0;
    }
    const bool is_class = kind == TypeKinds::Kind::kClass;
    const auto it = wanted.find(ObjectName(object));
    if (it == wanted.end()) return true;

    for (Bind* bind : it->second) {
      if (bind->Type() || (bind->TypeKind() == Bind::Kind::kClass) != is_class) continue;
      const Object default_object =
          is_class ? DefaultObject(game_thread, Class(object.Address())) : Object();
      bind->SetOutcome(Struct(object.Address()), default_object, {});
      --remaining;
    }
    return remaining != 0;
  });
  resolution.types = timing::Clock::now() - start;
  return enums;
}

// The game's value named `name` in `values`, stored as "ECharacterDownType::Prone" (an enum class
// or a namespaced enum) or "Prone" (research/engine.md, "Enums").
const EnumValue* FindValue(std::span<const EnumValue> values, std::string_view enum_name,
                           std::string_view name) {
  for (const EnumValue& v : values) {
    const std::string_view stored = v.name;
    if (stored == name) return &v;
    if (stored.size() == enum_name.size() + 2 + name.size() && stored.starts_with(enum_name) &&
        stored.substr(enum_name.size(), 2) == "::" && stored.ends_with(name)) {
      return &v;
    }
  }
  return nullptr;
}

// What differs between a declared enum and the game's (empty if none is found), one line each.
std::vector<std::string> EnumProblems(const EnumDeclaration& declared, Enum enumeration) {
  if (!enumeration) return {std::format("{}: no enum of that name", declared.name)};

  std::vector<std::string> problems;
  const std::vector<EnumValue> values = EnumValues(enumeration);
  for (const EnumEntry& entry : declared.values) {
    const EnumValue* value = FindValue(values, declared.name, entry.name);
    if (value == nullptr) {
      problems.push_back(std::format("{}::{}: no such value", declared.name, entry.name));
    } else if (value->value != entry.value) {
      problems.push_back(std::format("{}::{}: is {}, declared {}", declared.name, entry.name,
                                     value->value, entry.value));
    }
  }
  return problems;
}

// Resolves the members of `bind`, whose type was found or not, adding one error per failure;
// returns how many failed.
int ResolveMembers(Bind& bind, std::vector<Error>& errors) {
  const std::string_view group = bind.Group().Name();
  if (!bind.Type()) {
    const std::string problem =
        bind.TypeKind() == Bind::Kind::kClass ? "no class of that name" : "no struct of that name";
    bind.SetOutcome({}, {}, problem);
    for (Member* member : bind.Members()) member->SetOutcome({}, "its type wasn't found");
    errors.push_back({std::format("{}: {}: {} (so neither are its {} members)", group, bind.Name(),
                                  problem, bind.Members().size())});
    return 1 + static_cast<int>(bind.Members().size());
  }

  int failures = 0;
  for (Member* member : bind.Members()) {
    member->SetOutcome({}, {});
    if (const Result<void> found = member->Find(bind.Type()); !found) {
      member->SetOutcome({}, found.error().message);
      errors.push_back(
          {std::format("{}: {}: {}", group, member->FullName(), found.error().message)});
      ++failures;
    }
  }
  return failures;
}

// Checks the enums `group` uses against the ones found, adding one error per difference; returns
// how many there were.
int ResolveEnums(Declarations& group, const std::map<std::string, Enum, std::less<>>& found,
                 std::vector<Error>& errors) {
  int failures = 0;
  for (std::size_t i = 0; i < group.Enums().size(); ++i) {
    const EnumDeclaration& declared = *group.Enums()[i].declaration;
    const Enum enumeration = found.find(declared.name)->second;
    std::string joined;
    for (const std::string& problem : EnumProblems(declared, enumeration)) {
      errors.push_back({std::format("{}: {}", group.Name(), problem)});
      joined += (joined.empty() ? "" : "; ") + problem;
      ++failures;
    }
    group.SetEnumOutcome(i, enumeration, std::move(joined));
  }
  return failures;
}

}  // namespace

Resolution Resolve(GameThread game_thread, std::span<Declarations* const> groups) {
  Resolution resolution;
  const std::map<std::string, Enum, std::less<>> enums = FindTypes(game_thread, groups, resolution);

  const timing::Clock::time_point start = timing::Clock::now();
  for (Declarations* group : groups) {
    int failures = 0;
    for (Bind* bind : group->Binds()) failures += ResolveMembers(*bind, resolution.errors);
    failures += ResolveEnums(*group, enums, resolution.errors);
    group->SetFailures(failures);
  }
  resolution.members = timing::Clock::now() - start;
  return resolution;
}

}  // namespace cvap::ue
