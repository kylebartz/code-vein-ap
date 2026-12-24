// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/fake_engine.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "base/memory.h"
#include "support/fake_memory.h"
#include "ue/ue.h"

namespace cvap::test {

namespace {
constexpr std::size_t kObjectSize = 0x100;  // room for every layout above
constexpr std::size_t kMaxObjects = 256;
}  // namespace

FakeEngine::FakeEngine(FakeMemory& memory)
    : memory_(memory),
      gnames_(memory.Allocate(8)),
      names_(memory.Allocate(kNamesNumElements + 8)),
      chunk_(memory.Allocate(std::size_t{16384} * 8)),
      array_(memory.Allocate(0x20)),
      items_(memory.Allocate(kObjItemSize * kMaxObjects)) {
  memory_.Write(gnames_, names_);
  memory_.Write(names_, chunk_);  // chunk 0
  memory_.Write(array_ + kObjObjects, items_);
  Name("None");  // name 0, as in the engine

  // Object 0 is the package /Script/CoreUObject, of class Package, whose class is Class (its own
  // class): the chain the mod follows to find Class. In this order, after name 0.
  // NOLINTNEXTLINE(cppcoreguidelines-prefer-member-initializer) -- it must follow name 0
  package_ = AddObject("/Script/CoreUObject", 0);
  class_ = AddObject("Class", 0, package_);
  memory_.Write(class_ + kObjectClass, class_);
  package_class_ = AddObject("Package", class_, package_);
  memory_.Write(package_ + kObjectClass, package_class_);
  // NOLINTNEXTLINE(cppcoreguidelines-prefer-member-initializer) -- it needs class_, set above
  object_ = MakeClass("Object", 0, 0x28, package_);
  memory_.Write(class_ + kStructSuper, object_);
  memory_.Write(package_class_ + kStructSuper, object_);
}

ue::Globals FakeEngine::Globals() const {
  return {.gnames = gnames_, .guobjectarray = array_, .process_event_slot = 0x3F};
}

int FakeEngine::Name(std::string_view text) {
  const memory::Address entry = memory_.Allocate(kNameEntryText + text.size() + 1);
  memory_.Write<int32_t>(entry, names_count_ << 1);  // bit 0 clear: narrow
  memory_.WriteString(entry + kNameEntryText, text);
  memory_.Write(chunk_ + (8 * static_cast<std::size_t>(names_count_)), entry);
  memory_.Write<int32_t>(names_ + kNamesNumElements, ++names_count_);
  return names_count_ - 1;
}

int FakeEngine::WideName(std::u16string_view text) {
  const memory::Address entry = memory_.Allocate(kNameEntryText + (2 * text.size()) + 2);
  memory_.Write<int32_t>(entry, (names_count_ << 1) | 1);  // bit 0 set: wide
  memory_.WriteU16string(entry + kNameEntryText, text);
  memory_.Write(chunk_ + (8 * static_cast<std::size_t>(names_count_)), entry);
  memory_.Write<int32_t>(names_ + kNamesNumElements, ++names_count_);
  return names_count_ - 1;
}

memory::Address FakeEngine::AddObject(std::string_view name, memory::Address cls,
                                      memory::Address outer, int32_t flags,
                                      int32_t internal_flags) {
  const memory::Address at = memory_.Allocate(kObjectSize);
  memory_.Write(at + kObjectFlags, flags);
  memory_.Write<int32_t>(at + kObjectIndex, objects_count_);
  memory_.Write(at + kObjectClass, cls);
  memory_.Write<int32_t>(at + kObjectName, this->Name(name));
  memory_.Write(at + kObjectOuter, outer);

  const memory::Address item = items_ + (kObjItemSize * static_cast<std::size_t>(objects_count_));
  memory_.Write(item, at);
  memory_.Write(item + kObjItemFlags, internal_flags);
  memory_.Write<int32_t>(array_ + kObjNum, ++objects_count_);
  if ((flags & kRfClassDefaultObject) != 0) memory_.Write(cls + kClassDefaultObject, at);
  return at;
}

memory::Address FakeEngine::MakeClass(std::string_view name, memory::Address super, int32_t size,
                                      memory::Address outer) {
  const memory::Address at = AddObject(name, class_, outer != 0 ? outer : package_);
  memory_.Write(at + kStructSuper, super);
  memory_.Write(at + kStructPropertiesSize, size);
  memory_.Write<int32_t>(at + kStructMinAlignment, 8);
  return at;
}

void FakeEngine::AppendField(memory::Address owner, memory::Address field) {
  memory::Address link = owner + kStructChildren;
  while (const auto next = memory::Read<memory::Address>(link)) link = next + kFieldNext;
  memory_.Write(link, field);
}

memory::Address FakeEngine::AddProperty(memory::Address owner, std::string_view name,
                                        memory::Address type, int32_t offset, int32_t size,
                                        uint64_t flags) {
  const memory::Address at = AddObject(name, type, owner);
  memory_.Write<int32_t>(at + kPropertyArrayDim, 1);
  memory_.Write(at + kPropertyElementSize, size);
  memory_.Write(at + kPropertyFlags, flags);
  memory_.Write(at + kPropertyOffset, offset);

  AppendField(owner, at);
  return at;
}

memory::Address FakeEngine::PropertyClass(std::string_view name) {
  const auto it = property_classes_.find(name);
  if (it != property_classes_.end()) return it->second;
  const memory::Address cls = MakeClass(name, object_);
  property_classes_.emplace(std::string(name), cls);
  return cls;
}

memory::Address FakeEngine::AddInnerProperty(memory::Address container, std::string_view name,
                                             memory::Address type, int32_t offset, int32_t size) {
  const memory::Address at = AddObject(name, type, container);
  memory_.Write<int32_t>(at + kPropertyArrayDim, 1);
  memory_.Write(at + kPropertyElementSize, size);
  memory_.Write(at + kPropertyOffset, offset);
  memory_.Write<uint8_t>(at + kBoolFieldMask, 0xFF);  // a whole bool, if it is one
  return at;
}

memory::Address FakeEngine::MakeStruct(std::string_view name, int32_t size) {
  if (script_struct_class_ == 0) script_struct_class_ = MakeClass("ScriptStruct", object_);
  const memory::Address at = AddObject(name, script_struct_class_, package_);
  memory_.Write(at + kStructPropertiesSize, size);
  memory_.Write<int32_t>(at + kStructMinAlignment, 8);
  return at;
}

memory::Address FakeEngine::AddFunction(memory::Address owner, std::string_view name,
                                        uint32_t flags, uint16_t parms_size, uint16_t return_offset,
                                        memory::Address func) {
  if (function_class_ == 0) function_class_ = MakeClass("Function", object_);
  const memory::Address at = AddObject(name, function_class_, owner);
  memory_.Write(at + kFunctionFlags, flags);
  memory_.Write(at + kFunctionParmsSize, parms_size);
  memory_.Write(at + kFunctionReturnOffset, return_offset);
  memory_.Write(at + kFunctionNative, func);

  AppendField(owner, at);
  return at;
}

}  // namespace cvap::test
