#include "ue/ue.hpp"

#include <windows.h>

#include <cstring>

namespace cvap::ue {

namespace {

// Layouts, stock UE 4.18 and checked in the live game (research/engine.md).
constexpr int kNamesPerChunk = 16384;
constexpr std::size_t kNamesNumElements = 0x400, kNameEntryText = 0x10;
constexpr std::size_t kObjObjects = 0x10, kObjNum = 0x1C, kObjItemSize = 0x18, kObjItemFlags = 8;
constexpr std::size_t kObjectFlags = 0x08, kObjectClass = 0x10, kObjectName = 0x18,
                      kObjectOuter = 0x20;
constexpr std::size_t kStructSuper = 0x30;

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
  std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof value);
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
  const auto chunk = read<std::uintptr_t>(names + 8 * (index / kNamesPerChunk));
  const auto entry = chunk ? read<std::uintptr_t>(chunk + 8 * (index % kNamesPerChunk)) : 0;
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

Object class_of(Object object) { return object ? read<Object>(object + kObjectClass) : 0; }

std::string object_name(Object object) {
  if (!object) return "None";
  return name(read<std::int32_t>(object + kObjectName),
              read<std::int32_t>(object + kObjectName + 4));
}

std::string class_name(Object object) { return object_name(class_of(object)); }

std::string path(Object object) {
  if (!object) return "None";
  // As UObjectBaseUtility::GetPathName: the outer's path, then ':' if the outer is not a package
  // but its own outer is (a subobject of a top-level object), else '.'.
  const Object outer = read<Object>(object + kObjectOuter);
  if (!outer) return object_name(object);
  const Object outer_outer = read<Object>(outer + kObjectOuter);
  const bool subobject =
      class_name(outer) != "Package" && outer_outer && class_name(outer_outer) == "Package";
  return path(outer) + (subobject ? ":" : ".") + object_name(object);
}

int object_count() {
  return g.guobjectarray ? read<int>(reinterpret_cast<std::uintptr_t>(g.guobjectarray) + kObjNum)
                         : 0;
}

Object object_at(int index, std::int32_t* internal_flags) {
  if (index < 0 || index >= object_count()) return 0;
  const auto items =
      read<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(g.guobjectarray) + kObjObjects);
  const std::uintptr_t item = items + kObjItemSize * static_cast<std::size_t>(index);
  if (internal_flags) *internal_flags = read<std::int32_t>(item + kObjItemFlags);
  return read<Object>(item);
}

bool busy(Object object, std::int32_t internal_flags) {
  return (internal_flags & kIfBusy) || (read<std::int32_t>(object + kObjectFlags) & kRfBusy);
}

// The class `Class`: the one object that is its own class, reached from any object in at most
// three steps (object, its class, the class of that).
static Object class_class() {
  Object c = class_of(object_at(0));
  for (int i = 0; i < 3 && c && class_of(c) != c; ++i) c = class_of(c);
  return c && class_of(c) == c ? c : 0;
}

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

}  // namespace cvap::ue
