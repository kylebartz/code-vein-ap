// A fake UE 4.18 engine in fake memory: a name pool, an object array and objects laid out as
// research/engine.md describes them (the layouts here are taken from there, not from ue.cpp).
#pragma once

#include <cstdint>
#include <string_view>

#include "base/memory.hpp"
#include "support/fake_memory.hpp"
#include "ue/ue.hpp"

namespace cvap::test {

class FakeEngine {
 public:
  // research/engine.md: FNamePool, GUObjectArray, UObject, UStruct, UProperty, UFunction, UEnum.
  static constexpr memory::Address kNamesNumElements = 0x400, kNameEntryText = 0x10;
  static constexpr memory::Address kObjObjects = 0x10, kObjNum = 0x1C, kObjItemSize = 0x18,
                                   kObjItemFlags = 8;
  static constexpr memory::Address kObjectFlags = 0x08, kObjectClass = 0x10, kObjectName = 0x18,
                                   kObjectOuter = 0x20;
  static constexpr memory::Address kFieldNext = 0x28, kStructSuper = 0x30, kStructChildren = 0x38,
                                   kStructPropertiesSize = 0x40, kStructMinAlignment = 0x44;
  static constexpr memory::Address kPropertyArrayDim = 0x30, kPropertyElementSize = 0x34,
                                   kPropertyFlags = 0x38, kPropertyOffset = 0x44;
  static constexpr memory::Address kBoolByteOffset = 0x71, kBoolFieldMask = 0x73;
  static constexpr memory::Address kFunctionFlags = 0x88, kFunctionParmsSize = 0x8E,
                                   kFunctionReturnOffset = 0x90, kFunctionNative = 0xB0;
  static constexpr memory::Address kEnumNames = 0x40;
  static constexpr std::int32_t kRfClassDefaultObject = 0x10, kRfNeedLoad = 0x400;
  static constexpr std::int32_t kIfPendingKill = 1 << 29;

  explicit FakeEngine(FakeMemory& memory);

  // The globals to give ue::set_globals (its process_event_slot is 0x3F, as on Steam).
  [[nodiscard]] ue::Globals globals() const;

  // A name in the pool: its index.
  int name(std::string_view text);
  int wide_name(std::u16string_view text);

  // An object in the array (internal_flags on its item), of class `cls`, named and inside `outer`.
  memory::Address object(std::string_view name, memory::Address cls, memory::Address outer = 0,
                         std::int32_t flags = 0, std::int32_t internal_flags = 0);
  // A class (its class is `Class`), deriving from `super`, of `size` bytes.
  memory::Address make_class(std::string_view name, memory::Address super, std::int32_t size = 0x28,
                             memory::Address outer = 0);
  // A property of `type` (a class such as IntProperty) appended to `owner`'s fields.
  memory::Address property(memory::Address owner, std::string_view name, memory::Address type,
                           std::int32_t offset, std::int32_t size, std::uint64_t flags = 0);
  // A function appended to `owner`'s fields.
  memory::Address function(memory::Address owner, std::string_view name, std::uint32_t flags,
                           std::uint16_t parms_size, std::uint16_t return_offset,
                           memory::Address func);

  [[nodiscard]] FakeMemory& memory() { return memory_; }
  [[nodiscard]] memory::Address package() const { return package_; }  // /Script/CoreUObject
  [[nodiscard]] memory::Address class_class() const { return class_; }
  [[nodiscard]] memory::Address object_class() const { return object_; }
  [[nodiscard]] memory::Address package_class() const { return package_class_; }

 private:
  void append_field(memory::Address owner, memory::Address field);

  FakeMemory& memory_;
  memory::Address gnames_ = 0, names_ = 0, chunk_ = 0, array_ = 0, items_ = 0;
  int names_count_ = 0, objects_count_ = 0;
  memory::Address class_ = 0, package_class_ = 0, package_ = 0, object_ = 0, function_class_ = 0;
};

}  // namespace cvap::test
