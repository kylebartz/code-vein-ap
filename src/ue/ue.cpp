#include "ue/ue.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cvap::ue {

namespace {

// Layouts, stock UE 4.18 and checked in the live game (research/engine.md).
constexpr int kNamesPerChunk = 16384;
constexpr std::size_t kNamesNumElements = 0x400, kNameEntryText = 0x10;
constexpr std::size_t kObjObjects = 0x10, kObjNum = 0x1C, kObjItemSize = 0x18, kObjItemFlags = 8;
constexpr std::size_t kObjectFlags = 0x08, kObjectClass = 0x10, kObjectName = 0x18,
                      kObjectOuter = 0x20;
constexpr std::size_t kFieldNext = 0x28, kStructSuper = 0x30, kStructChildren = 0x38,
                      kStructPropertiesSize = 0x40, kStructMinAlignment = 0x44;
constexpr std::size_t kPropertyArrayDim = 0x30, kPropertyElementSize = 0x34, kPropertyFlags = 0x38,
                      kPropertyOffset = 0x44;
constexpr std::size_t kBoolByteOffset = 0x71, kBoolFieldMask = 0x73;
constexpr std::size_t kEnumNames = 0x40;  // TArray<TPair<FName, int64>>
// UFunction, not stock: found with tools/frida/inspect.js and checked against known signatures.
constexpr std::size_t kFunctionFlags = 0x88, kFunctionParmsSize = 0x8E,
                      kFunctionReturnOffset = 0x90, kFunctionNative = 0xB0;

// EObjectFlags and EInternalObjectFlags (4.18) of objects being loaded or destroyed: the co-op
// mod's load guard (research/prior-art.md).
constexpr std::int32_t kRfClassDefaultObject = 0x10;
constexpr std::int32_t kRfBusy = 0x200 | 0x400 | 0x1000 | 0x2000 | 0x8000 | 0x10000;
// NeedInitialization NeedLoad NeedPostLoad NeedPostLoadSubobjects BeginDestroyed FinishDestroyed
constexpr std::int32_t kIfBusy = (1 << 26) | (1 << 27) | (1 << 28) | (1 << 29);
// Async AsyncLoading Unreachable PendingKill

Globals g;

template <typename T>
T read(std::uintptr_t address) {
  T value;
  std::memcpy(static_cast<void*>(&value), reinterpret_cast<const void*>(address), sizeof value);
  return value;
}

std::uintptr_t names_array() {
  return g.gnames ? read<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(g.gnames)) : 0;
}

void append_utf8(std::string& out, const char16_t* text) {
  for (std::size_t i = 0; text[i]; ++i) {
    char32_t c = text[i];
    if (c >= 0xD800 && c < 0xDC00 && text[i + 1] >= 0xDC00 && text[i + 1] < 0xE000) {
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
}

}  // namespace

void set_globals(const Globals& globals) { g = globals; }

bool started() {
  return names_array() && g.guobjectarray &&
         read<int>(reinterpret_cast<std::uintptr_t>(g.guobjectarray) + kObjNum) > 0;
}

std::string name(std::int32_t index, std::int32_t number) {
  const std::uintptr_t names = names_array();
  if (!names || index < 0 || index >= read<int>(names + kNamesNumElements)) return {};
  const auto chunk =
      read<std::uintptr_t>(names + (8 * static_cast<std::size_t>(index / kNamesPerChunk)));
  const auto entry =
      chunk ? read<std::uintptr_t>(chunk + (8 * static_cast<std::size_t>(index % kNamesPerChunk)))
            : 0;
  if (!entry) return {};
  std::string out;
  if (read<std::int32_t>(entry) & 1) {
    append_utf8(out, reinterpret_cast<const char16_t*>(entry + kNameEntryText));
  } else {
    out = reinterpret_cast<const char*>(entry + kNameEntryText);
  }
  if (number > 0) out += "_" + std::to_string(number - 1);
  return out;
}

Object outer(Object object) { return object ? read<Object>(object + kObjectOuter) : 0; }

Object class_of(Object object) { return object ? read<Object>(object + kObjectClass) : 0; }

std::string object_name(Object object) {
  if (!object) return "None";
  return name(read<std::int32_t>(object + kObjectName),
              read<std::int32_t>(object + kObjectName + 4));
}

std::string class_name(Object object) { return object_name(class_of(object)); }

// NOLINTNEXTLINE(misc-no-recursion) -- as deep as the chain of outers, a few levels
std::string path(Object object) {
  if (!object) return "None";
  // As UObjectBaseUtility::GetPathName: the outer's path, then ':' if the outer is not a package
  // but its own outer is (a subobject of a top-level object), else '.'.
  const Object parent = outer(object);
  if (!parent) return object_name(object);
  const Object grandparent = outer(parent);
  const bool subobject =
      class_name(parent) != "Package" && grandparent && class_name(grandparent) == "Package";
  return path(parent) + (subobject ? ":" : ".") + object_name(object);
}

int object_count() {
  return g.guobjectarray ? read<int>(reinterpret_cast<std::uintptr_t>(g.guobjectarray) + kObjNum)
                         : 0;
}

Object object_at(int index, std::int32_t* internal_flags) {
  if (index < 0 || index >= object_count()) return 0;
  const auto items =
      read<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(g.guobjectarray) + kObjObjects);
  const std::uintptr_t item = items + (kObjItemSize * static_cast<std::size_t>(index));
  if (internal_flags) *internal_flags = read<std::int32_t>(item + kObjItemFlags);
  return read<Object>(item);
}

bool busy(Object object, std::int32_t internal_flags) {
  return (internal_flags & kIfBusy) || (read<std::int32_t>(object + kObjectFlags) & kRfBusy);
}

// The class `Class`: the one object that is its own class, reached from any object in at most
// three steps (object, its class, the class of that).
namespace {

Object class_class() {
  Object c = class_of(object_at(0));
  for (int i = 0; i < 3 && c && class_of(c) != c; ++i) c = class_of(c);
  return c && class_of(c) == c ? c : 0;
}

}  // namespace

bool is_class(Object object) {
  // Blueprint classes are BlueprintGeneratedClass objects, which derive from Class.
  const Object cls = class_class();
  return cls && is_a(object, cls);
}

Object super_class(Object cls) { return cls ? read<Object>(cls + kStructSuper) : 0; }

bool is_a(Object object, Object cls) {
  for (Object c = class_of(object); c; c = super_class(c)) {
    if (c == cls) return true;
  }
  return false;
}

Object find_class(std::string_view name) {
  Object found = 0;
  for_each_object([&](Object object) {
    if (is_class(object) && object_name(object) == name) found = object;
    return !found;
  });
  return found;
}

bool is_default_object(Object object) {
  return object && (read<std::int32_t>(object + kObjectFlags) & kRfClassDefaultObject);
}

Object default_object(Object cls) {
  Object found = 0;
  for_each_object([&](Object object) {
    if (class_of(object) == cls && is_default_object(object)) found = object;
    return !found;
  });
  return found;
}

Object find_instance(Object cls) {
  Object found = 0;
  for_each_object([&](Object object) {
    if (!is_default_object(object) && is_a(object, cls)) found = object;
    return !found;
  });
  return found;
}

namespace {

bool is_property(Object field) {
  const std::string type = class_name(field);
  return type.size() > 8 && type.ends_with("Property");
}

bool is_function(Object field) {
  const std::string type = class_name(field);
  return type == "Function" || type == "DelegateFunction";
}

}  // namespace

int struct_size(Object structure) { return read<std::int32_t>(structure + kStructPropertiesSize); }
int struct_alignment(Object structure) {
  return read<std::int32_t>(structure + kStructMinAlignment);
}

std::vector<Property> properties(Object structure) {
  std::vector<Property> out;
  for (auto f = read<Object>(structure + kStructChildren); f; f = read<Object>(f + kFieldNext)) {
    if (!is_property(f)) continue;
    Property p{.field = f,
               .name = object_name(f),
               .type = class_name(f),
               .offset = read<std::int32_t>(f + kPropertyOffset),
               .size = read<std::int32_t>(f + kPropertyElementSize),
               .array_dim = read<std::int32_t>(f + kPropertyArrayDim),
               .flags = read<std::uint64_t>(f + kPropertyFlags)};
    if (p.type == "BoolProperty") {
      p.offset += read<std::uint8_t>(f + kBoolByteOffset);
      p.bit_mask = read<std::uint8_t>(f + kBoolFieldMask);
    }
    out.push_back(std::move(p));
  }
  return out;
}

std::vector<Object> functions(Object structure) {
  std::vector<Object> out;
  for (auto f = read<Object>(structure + kStructChildren); f; f = read<Object>(f + kFieldNext)) {
    if (is_function(f)) out.push_back(f);
  }
  return out;
}

std::vector<EnumValue> enum_values(Object enumeration) {
  std::vector<EnumValue> out;
  const auto data = read<std::uintptr_t>(enumeration + kEnumNames);
  const int count = read<std::int32_t>(enumeration + kEnumNames + 8);
  for (int i = 0; data && i < count; ++i) {
    const std::uintptr_t pair = data + (16 * static_cast<std::size_t>(i));
    out.push_back({.name = name(read<std::int32_t>(pair), read<std::int32_t>(pair + 4)),
                   .value = read<std::int64_t>(pair + 8)});
  }
  return out;
}

int property_offset(Object structure, std::string_view name) {
  for (Object s = structure; s; s = super_class(s)) {
    for (const Property& p : properties(s)) {
      if (p.name == name) return p.offset;
    }
  }
  return -1;
}

Object find_function(std::string_view name) {
  const std::size_t colon = name.find(':');
  if (colon == std::string_view::npos) return 0;
  const std::string_view function = name.substr(colon + 1);
  for (Object c = find_class(name.substr(0, colon)); c; c = super_class(c)) {
    for (const Object f : functions(c)) {
      if (object_name(f) == function) return f;
    }
  }
  return 0;
}

FunctionInfo function_info(Object function) {
  FunctionInfo info;
  info.flags = read<std::uint32_t>(function + kFunctionFlags);
  info.parms_size = read<std::uint16_t>(function + kFunctionParmsSize);
  const auto ret = read<std::uint16_t>(function + kFunctionReturnOffset);
  info.return_offset = ret == 0xFFFF ? -1 : ret;
  info.func = read<std::uintptr_t>(function + kFunctionNative);
  if (info.func && (info.flags & 0x400)) info.native = follow_jmps(info.func);
  return info;
}

void call(Object object, Object function, void* params) {
  using ProcessEvent = void (*)(Object, Object, void*);
  const auto vtable = read<std::uintptr_t>(object);
  const auto process_event =
      read<ProcessEvent>(vtable + (8 * static_cast<std::size_t>(g.process_event_slot)));
  process_event(object, function, params);
}

std::uintptr_t follow_jmps(std::uintptr_t address) {
  for (int i = 0; i < 3 && read<std::uint8_t>(address) == 0xE9; ++i) {
    address = address + 5 + read<std::int32_t>(address + 1);
  }
  return address;
}

}  // namespace cvap::ue
