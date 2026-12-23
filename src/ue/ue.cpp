#include "ue/ue.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/error.hpp"
#include "base/memory.hpp"
#include "ue/game_thread.hpp"

namespace cvap::ue {

namespace {

using memory::Address;
using memory::read;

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

// EFunctionFlags and EPropertyFlags (4.18).
constexpr std::uint32_t kFuncNative = 0x400;
constexpr std::uint64_t kCpfParm = 0x80;

// EObjectFlags and EInternalObjectFlags (4.18) of objects being loaded or destroyed: the co-op
// mod's load guard (research/prior-art.md).
constexpr std::int32_t kRfClassDefaultObject = 0x10;
constexpr std::int32_t kRfBusy = 0x200 | 0x400 | 0x1000 | 0x2000 | 0x8000 | 0x10000;
// NeedInitialization NeedLoad NeedPostLoad NeedPostLoadSubobjects BeginDestroyed FinishDestroyed
constexpr std::int32_t kIfBusy = (1 << 26) | (1 << 27) | (1 << 28) | (1 << 29);
// Async AsyncLoading Unreachable PendingKill

Globals g;

Address names_array() { return g.gnames != 0 ? read<Address>(g.gnames) : 0; }

void append_utf8(std::string& out, std::u16string_view text) {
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
}

// An index scaled to a byte offset: index * size.
Address scaled(int index, std::size_t size) { return static_cast<std::size_t>(index) * size; }

template <typename Handle>
Handle read_handle(Address address) {
  return Handle(read<Address>(address));
}

}  // namespace

void set_globals(const Globals& globals) { g = globals; }

bool started() {
  return names_array() != 0 && g.guobjectarray != 0 && read<int>(g.guobjectarray + kObjNum) > 0;
}

std::string name(std::int32_t index, std::int32_t number) {
  const Address names = names_array();
  if (names == 0 || index < 0 || index >= read<int>(names + kNamesNumElements)) return {};
  const auto chunk = read<Address>(names + scaled(index / kNamesPerChunk, 8));
  const Address entry = chunk != 0 ? read<Address>(chunk + scaled(index % kNamesPerChunk, 8)) : 0;
  if (entry == 0) return {};

  std::string out;
  if ((read<std::int32_t>(entry) & 1) != 0) {
    append_utf8(out, memory::read_u16string(entry + kNameEntryText));
  } else {
    out = memory::read_string(entry + kNameEntryText);
  }

  if (number > 0) out += "_" + std::to_string(number - 1);
  return out;
}

Object outer(Object object) {
  return object ? read_handle<Object>(object.address() + kObjectOuter) : Object();
}

Class class_of(Object object) {
  return object ? read_handle<Class>(object.address() + kObjectClass) : Class();
}

std::string object_name(Object object) {
  if (!object) return "None";
  return name(read<std::int32_t>(object.address() + kObjectName),
              read<std::int32_t>(object.address() + kObjectName + 4));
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

int detail::object_count() {
  return g.guobjectarray != 0 ? read<int>(g.guobjectarray + kObjNum) : 0;
}

Object detail::object_at(int index, std::int32_t* internal_flags) {
  if (index < 0 || index >= object_count()) return {};
  const auto items = read<Address>(g.guobjectarray + kObjObjects);
  const Address item = items + scaled(index, kObjItemSize);
  if (internal_flags != nullptr) *internal_flags = read<std::int32_t>(item + kObjItemFlags);
  return read_handle<Object>(item);
}

bool busy(Object object, std::int32_t internal_flags) {
  return (internal_flags & kIfBusy) != 0 ||
         (read<std::int32_t>(object.address() + kObjectFlags) & kRfBusy) != 0;
}

namespace {

// The class `Class`: the one object that is its own class, reached from any object in at most
// three steps (object, its class, the class of that).
Class class_class() {
  Class c = class_of(detail::object_at(0));
  for (int i = 0; i < 3 && c && class_of(c) != c; ++i) c = class_of(c);
  return c && class_of(c) == c ? c : Class();
}

}  // namespace

bool is_class(Object object) {
  // Blueprint classes are BlueprintGeneratedClass objects, which derive from Class.
  const Class cls = class_class();
  return cls && is_a(object, cls);
}

Class as_class(Object object) { return is_class(object) ? Class(object.address()) : Class(); }

Struct as_struct(Object object) {
  const std::string kind = class_name(object);
  const bool is_struct = is_class(object) || kind == "ScriptStruct" || kind == "UserDefinedStruct";
  return is_struct ? Struct(object.address()) : Struct();
}

Enum as_enum(Object object) {
  const std::string kind = class_name(object);
  return kind == "Enum" || kind == "UserDefinedEnum" ? Enum(object.address()) : Enum();
}

Class super_class(Struct structure) {
  return structure ? read_handle<Class>(structure.address() + kStructSuper) : Class();
}

bool is_a(Object object, Class cls) {
  for (Class c = class_of(object); c; c = super_class(c)) {
    if (c == cls) return true;
  }
  return false;
}

Class find_class(GameThread game_thread, std::string_view name) {
  Class found;
  for_each_object(game_thread, [&](Object object) {
    if (is_class(object) && object_name(object) == name) found = Class(object.address());
    return !found;
  });
  return found;
}

bool is_default_object(Object object) {
  return object &&
         (read<std::int32_t>(object.address() + kObjectFlags) & kRfClassDefaultObject) != 0;
}

Object default_object(GameThread game_thread, Class cls) {
  Object found;
  for_each_object(game_thread, [&](Object object) {
    if (class_of(object) == cls && is_default_object(object)) found = object;
    return !found;
  });
  return found;
}

Object find_instance(GameThread game_thread, Class cls) {
  Object found;
  for_each_object(game_thread, [&](Object object) {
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

// A struct's own fields, in order.
template <typename Fn>
void for_each_field(Struct structure, Fn fn) {
  for (auto f = read_handle<Object>(structure.address() + kStructChildren); f;
       f = read_handle<Object>(f.address() + kFieldNext)) {
    fn(f);
  }
}

}  // namespace

int struct_size(Struct structure) {
  return read<std::int32_t>(structure.address() + kStructPropertiesSize);
}
int struct_alignment(Struct structure) {
  return read<std::int32_t>(structure.address() + kStructMinAlignment);
}

std::vector<PropertyInfo> properties(Struct structure) {
  std::vector<PropertyInfo> out;
  for_each_field(structure, [&](Object f) {
    if (!is_property(f)) return;
    const Address at = f.address();
    PropertyInfo p{.field = Property(at),
                   .name = object_name(f),
                   .type = class_name(f),
                   .offset = read<std::int32_t>(at + kPropertyOffset),
                   .size = read<std::int32_t>(at + kPropertyElementSize),
                   .array_dim = read<std::int32_t>(at + kPropertyArrayDim),
                   .flags = read<std::uint64_t>(at + kPropertyFlags)};

    if (p.type == "BoolProperty") {
      p.offset += read<std::uint8_t>(at + kBoolByteOffset);
      p.bit_mask = read<std::uint8_t>(at + kBoolFieldMask);
    }
    out.push_back(std::move(p));
  });
  return out;
}

std::vector<Function> functions(Struct structure) {
  std::vector<Function> out;
  for_each_field(structure, [&](Object f) {
    if (is_function(f)) out.emplace_back(f.address());
  });
  return out;
}

std::vector<EnumValue> enum_values(Enum enumeration) {
  std::vector<EnumValue> out;
  const auto data = read<Address>(enumeration.address() + kEnumNames);
  const int count = read<std::int32_t>(enumeration.address() + kEnumNames + 8);

  for (int i = 0; data != 0 && i < count; ++i) {
    const Address pair = data + scaled(i, 16);
    out.push_back({.name = name(read<std::int32_t>(pair), read<std::int32_t>(pair + 4)),
                   .value = read<std::int64_t>(pair + 8)});
  }
  return out;
}

int property_offset(Struct structure, std::string_view name) {
  for (Struct s = structure; s; s = super_class(s)) {
    for (const PropertyInfo& p : properties(s)) {
      if (p.name == name) return p.offset;
    }
  }
  return -1;
}

Function find_function(GameThread game_thread, std::string_view name) {
  const std::size_t colon = name.find(':');
  if (colon == std::string_view::npos) return {};
  const std::string_view function = name.substr(colon + 1);

  for (Class c = find_class(game_thread, name.substr(0, colon)); c; c = super_class(c)) {
    for (const Function f : functions(c)) {
      if (object_name(f) == function) return f;
    }
  }
  return {};
}

FunctionInfo function_info(Function function) {
  const Address at = function.address();
  FunctionInfo info;
  info.flags = read<std::uint32_t>(at + kFunctionFlags);
  info.parms_size = read<std::uint16_t>(at + kFunctionParmsSize);
  const auto ret = read<std::uint16_t>(at + kFunctionReturnOffset);
  info.return_offset = ret == 0xFFFF ? -1 : ret;
  info.func = read<Address>(at + kFunctionNative);
  if (info.func != 0 && (info.flags & kFuncNative) != 0) info.native = follow_jmps(info.func);
  return info;
}

Params::Params(Function function)
    : function_(function),
      info_(function_info(function)),
      bytes_(static_cast<std::size_t>(info_.parms_size)) {}

Result<std::span<std::byte>> Params::parameter_bytes(std::string_view parameter, std::size_t size) {
  for (const PropertyInfo& p : properties(function_)) {
    if (p.name != parameter || (p.flags & kCpfParm) == 0) continue;
    const auto offset = static_cast<std::size_t>(p.offset);
    if (std::cmp_less(p.size, size) || offset + size > bytes_.size()) {
      return fail(std::format("{}'s parameter {} is {} bytes, not {}", object_name(function_),
                              parameter, p.size, size));
    }
    return std::span(bytes_).subspan(offset, size);
  }
  return fail(std::format("{} has no parameter {}", object_name(function_), parameter));
}

Result<std::span<const std::byte>> Params::return_bytes(std::size_t size) const {
  const auto offset = static_cast<std::size_t>(info_.return_offset);
  if (info_.return_offset < 0 || offset + size > bytes_.size()) {
    return fail(std::format("{} returns no value of {} bytes", object_name(function_), size));
  }
  return std::span(bytes_).subspan(offset, size);
}

void call(GameThread game_thread, Object object, Params& params) {
  game_thread.check();
  using ProcessEvent = void (*)(Address object, Address function, void* params);
  const auto vtable = read<Address>(object.address());
  const auto process_event =
      memory::function<ProcessEvent>(read<Address>(vtable + scaled(g.process_event_slot, 8)));
  process_event(object.address(), params.function().address(), params.bytes().data());
}

Address follow_jmps(Address address) {
  for (int i = 0; i < 3 && read<std::uint8_t>(address) == 0xE9; ++i) {
    address = address + 5 +
              static_cast<Address>(static_cast<std::intptr_t>(read<std::int32_t>(address + 1)));
  }
  return address;
}

}  // namespace cvap::ue
