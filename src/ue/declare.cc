// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/declare.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/error.h"
#include "base/memory.h"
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
  return Shape{.bit_mask = info.bit_mask, .stride = 0, .map = {}, .set = {}};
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
  return Shape{};
}

Property ArrayInner(Property array) { return InnerAt(array, kPropertyInner); }
Property MapKey(Property map) { return InnerAt(map, kPropertyInner); }
Property MapValue(Property map) { return InnerAt(map, kMapValueProperty); }
Property SetElement(Property set) { return InnerAt(set, kPropertyInner); }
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
  return Shape{.bit_mask = info.bit_mask, .stride = 0, .map = {}, .set = {}};
}

Member::Member(Bind& owner, std::string_view name) : owner_(owner), name_(name) {
  owner.members_.push_back(this);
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

// Every bound type of `groups`, found in one pass over the object array, then the classes' default
// objects in a second.
void FindTypes(GameThread game_thread, std::span<Declarations* const> groups) {
  std::map<std::string, std::vector<Bind*>, std::less<>> wanted;
  for (const Declarations* group : groups) {
    for (Bind* bind : group->Binds()) {
      bind->SetOutcome({}, {}, {});
      wanted[std::string(bind->Name())].push_back(bind);
    }
  }

  std::map<Address, Struct> found;  // class address -> the class, for the default objects
  ForEachObject(game_thread, [&](Object object) {
    const bool is_class = IsClass(object);
    if (!is_class && !IsScriptStruct(object)) return true;
    const auto it = wanted.find(ObjectName(object));
    if (it == wanted.end()) return true;

    for (Bind* bind : it->second) {
      if (bind->Type() || (bind->TypeKind() == Bind::Kind::kClass) != is_class) continue;
      bind->SetOutcome(Struct(object.Address()), {}, {});
      if (is_class) found.emplace(object.Address(), Struct(object.Address()));
    }
    return true;
  });

  std::map<Address, Object> defaults;
  ForEachObject(game_thread, [&](Object object) {
    if (IsDefaultObject(object) && found.contains(ClassOf(object).Address())) {
      defaults.emplace(ClassOf(object).Address(), object);
    }
    return true;
  });

  for (const auto& [name, binds] : wanted) {
    for (Bind* bind : binds) {
      if (!bind->Type()) continue;
      const auto it = defaults.find(bind->Type().Address());
      bind->SetOutcome(bind->Type(), it != defaults.end() ? it->second : Object(), {});
    }
  }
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

}  // namespace

std::vector<Error> Resolve(GameThread game_thread, std::span<Declarations* const> groups) {
  FindTypes(game_thread, groups);

  std::vector<Error> errors;
  for (Declarations* group : groups) {
    int failures = 0;
    for (Bind* bind : group->Binds()) failures += ResolveMembers(*bind, errors);
    group->SetFailures(failures);
  }
  return errors;
}

}  // namespace cvap::ue
