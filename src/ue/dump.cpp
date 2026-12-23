#include "ue/dump.hpp"

#include <windows.h>

#include <cstdint>
#include <format>
#include <iterator>
#include <string>
#include <utility>

#include "base/memory.hpp"
#include "ue/game_thread.hpp"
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

void dump_property(std::string& out, const char* kind, const PropertyInfo& p) {
  line(out, "{}\t{}\t{}\t0x{:X}\t0x{:X}\t{}\t0x{:016X}\t0x{:02X}", kind, p.name, p.type,
       as_unsigned(p.offset), as_unsigned(p.size), p.array_dim, p.flags, unsigned{p.bit_mask});
}

}  // namespace

std::string dump_types(GameThread game_thread) {
  const memory::Address image = memory::address(GetModuleHandleW(nullptr));
  std::string out;
  out.reserve(16 << 20);

  for_each_object(game_thread, [&](Object object) {
    if (is_default_object(object)) return true;
    if (const Struct type = as_struct(object)) {
      const Class super = super_class(type);
      line(out, "{}\t{}\t{}\t{}\t0x{:X}\t0x{:X}", is_class(type) ? "class" : "struct", path(type),
           class_name(type), super ? path(super) : "-", as_unsigned(struct_size(type)),
           as_unsigned(struct_alignment(type)));

      for (const PropertyInfo& p : properties(type)) dump_property(out, "prop", p);
      for (const Function f : functions(type)) {
        const FunctionInfo info = function_info(f);
        // Func as the exe has it (a stub), as an RVA like the SDK's.
        line(out, "func\t{}\t0x{:08X}\t0x{:X}\t{}\t0x{:X}", object_name(f), info.flags,
             as_unsigned(info.parms_size), info.return_offset, info.func ? info.func - image : 0);
        for (const PropertyInfo& p : properties(f)) dump_property(out, "param", p);
      }
    } else if (const Enum enumeration = as_enum(object)) {
      line(out, "enum\t{}\t{}", path(enumeration), class_name(enumeration));
      for (const EnumValue& v : enum_values(enumeration)) {
        line(out, "value\t{}\t{}", v.name, v.value);
      }
    }
    return true;
  });
  return out;
}

}  // namespace cvap::ue
