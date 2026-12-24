// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A fake UE 4.18 engine in fake memory: a name pool, an object array and objects laid out as
// research/engine.md describes them (the layouts here are taken from there, not from ue.cc).
#ifndef TESTS_UE_FAKE_ENGINE_H_
#define TESTS_UE_FAKE_ENGINE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "base/memory.h"
#include "support/fake_memory.h"
#include "ue/ue.h"

namespace cvap::test {

class FakeEngine {
 public:
  // research/engine.md: FNamePool, GUObjectArray, UObject, UStruct, UProperty, UFunction, UEnum.
  static constexpr memory::Address kNamesNumElements = 0x400;
  static constexpr memory::Address kNameEntryText = 0x10;
  static constexpr memory::Address kObjObjects = 0x10;
  static constexpr memory::Address kObjNum = 0x1C;
  static constexpr memory::Address kObjItemSize = 0x18;
  static constexpr memory::Address kObjItemFlags = 8;
  static constexpr memory::Address kObjectFlags = 0x08;
  static constexpr memory::Address kObjectIndex = 0x0C;
  static constexpr memory::Address kObjectClass = 0x10;
  static constexpr memory::Address kObjectName = 0x18;
  static constexpr memory::Address kObjectOuter = 0x20;
  static constexpr memory::Address kFieldNext = 0x28;
  static constexpr memory::Address kStructSuper = 0x30;
  static constexpr memory::Address kStructChildren = 0x38;
  static constexpr memory::Address kStructPropertiesSize = 0x40;
  static constexpr memory::Address kStructMinAlignment = 0x44;
  static constexpr memory::Address kPropertyArrayDim = 0x30;
  static constexpr memory::Address kPropertyElementSize = 0x34;
  static constexpr memory::Address kPropertyFlags = 0x38;
  static constexpr memory::Address kPropertyOffset = 0x44;
  static constexpr memory::Address kBoolByteOffset = 0x71;
  static constexpr memory::Address kBoolFieldMask = 0x73;
  static constexpr memory::Address kClassDefaultObject = 0xF8;  // UClass::ClassDefaultObject
  static constexpr memory::Address kFunctionFlags = 0x88;
  static constexpr memory::Address kFunctionParmsSize = 0x8E;
  static constexpr memory::Address kFunctionReturnOffset = 0x90;
  static constexpr memory::Address kFunctionNative = 0xB0;
  static constexpr memory::Address kEnumNames = 0x40;
  // What a container or struct property holds (research/engine.md, "Containers").
  static constexpr memory::Address kPropertyInner = 0x70;  // Inner, KeyProp, ElementProp, Struct
  static constexpr memory::Address kMapValueProperty = 0x78;
  static constexpr memory::Address kMapValueOffset = 0x84;  // FScriptMapLayout::ValueOffset
  static constexpr memory::Address kMapElementSize = 0x94;  // its FScriptSetLayout::Size
  static constexpr memory::Address kSetElementSize = 0x84;  // USetProperty's FScriptSetLayout::Size
  // An enum property's UEnum (research/engine.md, "Enums"): UEnumProperty's after its
  // UnderlyingProp (at kPropertyInner), UByteProperty's at kPropertyInner.
  static constexpr memory::Address kEnumPropertyEnum = 0x78;
  static constexpr int32_t kRfClassDefaultObject = 0x10;
  static constexpr int32_t kRfNeedLoad = 0x400;
  static constexpr int32_t kIfPendingKill = 1 << 29;

  // An engine in `memory` with the name pool, the object array and the CoreUObject classes.
  explicit FakeEngine(FakeMemory& memory);

  // The globals to give ue::SetGlobals (its process_event_slot is 0x3F, as on Steam).
  [[nodiscard]] ue::Globals Globals() const;

  // A name in the pool (a wide one for WideName): its index.
  int Name(std::string_view text);
  int WideName(std::u16string_view text);

  // An object in the array (internal_flags on its item), of class `cls`, named and inside `outer`;
  // with kRfClassDefaultObject in `flags`, `cls`'s default object too.
  memory::Address AddObject(std::string_view name, memory::Address cls, memory::Address outer = 0,
                            int32_t flags = 0, int32_t internal_flags = 0);
  // A class (its class is `Class`), deriving from `super`, of `size` bytes.
  memory::Address MakeClass(std::string_view name, memory::Address super, int32_t size = 0x28,
                            memory::Address outer = 0);
  // A property of `type` (a class such as IntProperty) appended to `owner`'s fields.
  memory::Address AddProperty(memory::Address owner, std::string_view name, memory::Address type,
                              int32_t offset, int32_t size, uint64_t flags = 0);
  // The property class `name` (IntProperty, MapProperty, …), made on first use.
  memory::Address PropertyClass(std::string_view name);
  // A property that is in no field list: a container's element, key or value, inside `container`.
  memory::Address AddInnerProperty(memory::Address container, std::string_view name,
                                   memory::Address type, int32_t offset, int32_t size);
  // A script struct (its class is ScriptStruct) of `size` bytes.
  memory::Address MakeStruct(std::string_view name, int32_t size);
  // An enum (its class is Enum) with these names, as stored ("E::Name"), and values.
  memory::Address MakeEnum(std::string_view name,
                           std::span<const std::pair<std::string_view, int64_t>> values);

  // A function appended to `owner`'s fields.
  memory::Address AddFunction(memory::Address owner, std::string_view name, uint32_t flags,
                              uint16_t parms_size, uint16_t return_offset, memory::Address func);

  [[nodiscard]] FakeMemory& Memory() { return memory_; }
  [[nodiscard]] memory::Address Package() const { return package_; }  // /Script/CoreUObject
  [[nodiscard]] memory::Address ClassClass() const { return class_; }
  [[nodiscard]] memory::Address ObjectClass() const { return object_; }
  [[nodiscard]] memory::Address PackageClass() const { return package_class_; }

 private:
  // Links `field` at the end of `owner`'s field list.
  void AppendField(memory::Address owner, memory::Address field);

  FakeMemory& memory_;
  memory::Address gnames_ = 0, names_ = 0, chunk_ = 0, array_ = 0, items_ = 0;
  int names_count_ = 0, objects_count_ = 0;
  memory::Address class_ = 0, package_class_ = 0, package_ = 0, object_ = 0, function_class_ = 0;
  memory::Address script_struct_class_ = 0, enum_class_ = 0;
  std::map<std::string, memory::Address, std::less<>> property_classes_;
};

}  // namespace cvap::test

#endif  // TESTS_UE_FAKE_ENGINE_H_
