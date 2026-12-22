#include "ue/dump.hpp"

#include <windows.h>

#include <cinttypes>
#include <cstdio>

#include "ue/ue.hpp"

namespace cvap::ue {

namespace {

template <typename... Args>
void line(std::string& out, const char* format, Args... args) {
  char buffer[1024];
  const int n = std::snprintf(buffer, sizeof buffer, format, args...);
  if (n > 0)
    out.append(buffer, static_cast<std::size_t>(n) < sizeof buffer ? n : sizeof buffer - 1);
  out += '\n';
}

void dump_property(std::string& out, const char* kind, const Property& p) {
  line(out, "%s\t%s\t%s\t0x%X\t0x%X\t%d\t0x%016" PRIX64 "\t0x%02X", kind, p.name.c_str(),
       p.type.c_str(), p.offset, p.size, p.array_dim, p.flags, p.bit_mask);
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
      line(out, "%s\t%s\t%s\t%s\t0x%X\t0x%X", is_struct ? "struct" : "class", path(object).c_str(),
           kind.c_str(), super ? path(super).c_str() : "-", struct_size(object),
           struct_alignment(object));
      for (const Property& p : properties(object)) dump_property(out, "prop", p);
      for (Object f : functions(object)) {
        const FunctionInfo info = function_info(f);
        // Func as the exe has it (a stub), as an RVA like the SDK's.
        const std::uintptr_t func = info.func;
        line(out, "func\t%s\t0x%08X\t0x%X\t%d\t0x%" PRIXPTR, object_name(f).c_str(), info.flags,
             info.parms_size, info.return_offset, func ? func - image : 0);
        for (const Property& p : properties(f)) dump_property(out, "param", p);
      }
    } else if (kind == "Enum" || kind == "UserDefinedEnum") {
      line(out, "enum\t%s\t%s", path(object).c_str(), kind.c_str());
      for (const EnumValue& v : enum_values(object)) {
        line(out, "value\t%s\t%" PRId64, v.name.c_str(), v.value);
      }
    }
    return true;
  });
  return out;
}

}  // namespace cvap::ue
