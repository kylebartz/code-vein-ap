#include "ue/fake_engine.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "base/memory.hpp"
#include "support/fake_memory.hpp"
#include "ue/ue.hpp"

namespace cvap::test {

namespace {
constexpr std::size_t kObjectSize = 0x100;  // room for every layout above
constexpr std::size_t kMaxObjects = 256;
}  // namespace

FakeEngine::FakeEngine(FakeMemory& memory)
    : memory_(memory),
      gnames_(memory.allocate(8)),
      names_(memory.allocate(kNamesNumElements + 8)),
      chunk_(memory.allocate(std::size_t{16384} * 8)),
      array_(memory.allocate(0x20)),
      items_(memory.allocate(kObjItemSize * kMaxObjects)) {
  memory_.write(gnames_, names_);
  memory_.write(names_, chunk_);  // chunk 0
  memory_.write(array_ + kObjObjects, items_);
  name("None");  // name 0, as in the engine

  // Object 0 is the package /Script/CoreUObject, of class Package, whose class is Class (its own
  // class): the chain the mod follows to find Class. In this order, after name 0.
  // NOLINTBEGIN(cppcoreguidelines-prefer-member-initializer) -- they must follow name 0
  package_ = object("/Script/CoreUObject", 0);
  class_ = object("Class", 0, package_);
  memory_.write(class_ + kObjectClass, class_);
  package_class_ = object("Package", class_, package_);
  memory_.write(package_ + kObjectClass, package_class_);
  object_ = make_class("Object", 0, 0x28, package_);
  memory_.write(class_ + kStructSuper, object_);
  memory_.write(package_class_ + kStructSuper, object_);
  // NOLINTEND(cppcoreguidelines-prefer-member-initializer)
}

ue::Globals FakeEngine::globals() const {
  return {.gnames = gnames_, .guobjectarray = array_, .process_event_slot = 0x3F};
}

int FakeEngine::name(std::string_view text) {
  const memory::Address entry = memory_.allocate(kNameEntryText + text.size() + 1);
  memory_.write<std::int32_t>(entry, names_count_ << 1);  // bit 0 clear: narrow
  memory_.write_string(entry + kNameEntryText, text);
  memory_.write(chunk_ + (8 * static_cast<std::size_t>(names_count_)), entry);
  memory_.write<std::int32_t>(names_ + kNamesNumElements, ++names_count_);
  return names_count_ - 1;
}

int FakeEngine::wide_name(std::u16string_view text) {
  const memory::Address entry = memory_.allocate(kNameEntryText + (2 * text.size()) + 2);
  memory_.write<std::int32_t>(entry, (names_count_ << 1) | 1);  // bit 0 set: wide
  memory_.write_u16string(entry + kNameEntryText, text);
  memory_.write(chunk_ + (8 * static_cast<std::size_t>(names_count_)), entry);
  memory_.write<std::int32_t>(names_ + kNamesNumElements, ++names_count_);
  return names_count_ - 1;
}

memory::Address FakeEngine::object(std::string_view name, memory::Address cls,
                                   memory::Address outer, std::int32_t flags,
                                   std::int32_t internal_flags) {
  const memory::Address at = memory_.allocate(kObjectSize);
  memory_.write(at + kObjectFlags, flags);
  memory_.write(at + kObjectClass, cls);
  memory_.write<std::int32_t>(at + kObjectName, this->name(name));
  memory_.write(at + kObjectOuter, outer);

  const memory::Address item = items_ + (kObjItemSize * static_cast<std::size_t>(objects_count_));
  memory_.write(item, at);
  memory_.write(item + kObjItemFlags, internal_flags);
  memory_.write<std::int32_t>(array_ + kObjNum, ++objects_count_);
  return at;
}

memory::Address FakeEngine::make_class(std::string_view name, memory::Address super,
                                       std::int32_t size, memory::Address outer) {
  const memory::Address at = object(name, class_, outer != 0 ? outer : package_);
  memory_.write(at + kStructSuper, super);
  memory_.write(at + kStructPropertiesSize, size);
  memory_.write<std::int32_t>(at + kStructMinAlignment, 8);
  return at;
}

void FakeEngine::append_field(memory::Address owner, memory::Address field) {
  memory::Address link = owner + kStructChildren;
  while (const auto next = memory::read<memory::Address>(link)) link = next + kFieldNext;
  memory_.write(link, field);
}

memory::Address FakeEngine::property(memory::Address owner, std::string_view name,
                                     memory::Address type, std::int32_t offset, std::int32_t size,
                                     std::uint64_t flags) {
  const memory::Address at = object(name, type, owner);
  memory_.write<std::int32_t>(at + kPropertyArrayDim, 1);
  memory_.write(at + kPropertyElementSize, size);
  memory_.write(at + kPropertyFlags, flags);
  memory_.write(at + kPropertyOffset, offset);

  append_field(owner, at);
  return at;
}

memory::Address FakeEngine::function(memory::Address owner, std::string_view name,
                                     std::uint32_t flags, std::uint16_t parms_size,
                                     std::uint16_t return_offset, memory::Address func) {
  if (function_class_ == 0) function_class_ = make_class("Function", object_);
  const memory::Address at = object(name, function_class_, owner);
  memory_.write(at + kFunctionFlags, flags);
  memory_.write(at + kFunctionParmsSize, parms_size);
  memory_.write(at + kFunctionReturnOffset, return_offset);
  memory_.write(at + kFunctionNative, func);

  append_field(owner, at);
  return at;
}

}  // namespace cvap::test
