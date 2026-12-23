#include "ue/dump.hpp"

#include <windows.h>

#include <cstdint>
#include <format>
#include <iterator>
#include <string>
#include <utility>

#include "ue/ue.hpp"

namespace cvap::ue {

namespace {

template <typename... Args>
void line(std::string& out, std::format_string<Args...> format, Args&&... args) {
  std::format_to(std::back_inserter(out), format, std::forward<Args>(args)...);
  out += '\n';
}

// Offsets and sizes as the engine stores them, printed as unsigned hex.
unsigned as_unsigned(int value) { return static_cast<unsigned>(value); }

void dump_property(std::string& out, const char* kind, const Property& p) {
  line(out, "{}\t{}\t{}\t0x{:X}\t0x{:X}\t{}\t0x{:016X}\t0x{:02X}", kind, p.name, p.type,
       as_unsigned(p.offset), as_unsigned(p.size), p.array_dim, p.flags, unsigned{p.bit_mask});
}

}  // namespace

std::string dump_types() {
  const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
  std::string out;
  out.reserve(16 << 20);
  for_each_object([&](Object object) {
    if (is_default_object(object)) return true;
    const std::string kind = class_name(object);
    const bool is_struct = kind == "ScriptStruct" || kind == "UserDefinedStruct";
    if (is_class(object) || is_struct) {
      const Object super = super_class(object);
      line(out, "{}\t{}\t{}\t{}\t0x{:X}\t0x{:X}", is_struct ? "struct" : "class", path(object),
           kind, super ? path(super) : "-", as_unsigned(struct_size(object)),
           as_unsigned(struct_alignment(object)));
      for (const Property& p : properties(object)) dump_property(out, "prop", p);
      for (const Object f : functions(object)) {
        const FunctionInfo info = function_info(f);
        // Func as the exe has it (a stub), as an RVA like the SDK's.
        const std::uintptr_t func = info.func;
        line(out, "func\t{}\t0x{:08X}\t0x{:X}\t{}\t0x{:X}", object_name(f), info.flags,
             as_unsigned(info.parms_size), info.return_offset, func ? func - image : 0);
        for (const Property& p : properties(f)) dump_property(out, "param", p);
      }
    } else if (kind == "Enum" || kind == "UserDefinedEnum") {
      line(out, "enum\t{}\t{}", path(object), kind);
      for (const EnumValue& v : enum_values(object)) {
        line(out, "value\t{}\t{}", v.name, v.value);
      }
    }
    return true;
  });
  return out;
}

}  // namespace cvap::ue
