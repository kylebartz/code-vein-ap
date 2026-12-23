// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/dump.h"

#include <windows.h>

#include <cstdint>
#include <format>
#include <iterator>
#include <string>
#include <utility>

#include "base/memory.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::ue {

namespace {

template <typename... Args>
void Line(std::string& out, std::format_string<Args...> format, Args&&... args) {
  std::format_to(std::back_inserter(out), format, std::forward<Args>(args)...);
  out += '\n';
}

// Offsets and sizes as the engine stores them, printed as unsigned hex.
uint32_t AsUnsigned(int32_t value) { return static_cast<uint32_t>(value); }

void DumpProperty(std::string& out, const char* kind, const PropertyInfo& p) {
  Line(out, "{}\t{}\t{}\t0x{:X}\t0x{:X}\t{}\t0x{:016X}\t0x{:02X}", kind, p.name, p.type,
       AsUnsigned(p.offset), AsUnsigned(p.size), p.array_dim, p.flags, uint32_t{p.bit_mask});
}

}  // namespace

std::string DumpTypes(GameThread game_thread) {
  const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
  std::string out;
  out.reserve(16 << 20);

  ForEachObject(game_thread, [&](Object object) {
    if (IsDefaultObject(object)) return true;
    if (const Struct type = AsStruct(object)) {
      const Class super = SuperClass(type);
      Line(out, "{}\t{}\t{}\t{}\t0x{:X}\t0x{:X}", IsClass(type) ? "class" : "struct", Path(type),
           ClassName(type), super ? Path(super) : "-", AsUnsigned(StructSize(type)),
           AsUnsigned(StructAlignment(type)));

      for (const PropertyInfo& p : Properties(type)) DumpProperty(out, "prop", p);
      for (const Function f : Functions(type)) {
        const FunctionInfo info = ReadFunctionInfo(f);
        // Func as the exe has it (a stub), as an RVA like the SDK's.
        Line(out, "func\t{}\t0x{:08X}\t0x{:X}\t{}\t0x{:X}", ObjectName(f), info.flags,
             AsUnsigned(info.parms_size), info.return_offset, info.func ? info.func - image : 0);
        for (const PropertyInfo& p : Properties(f)) DumpProperty(out, "param", p);
      }
    } else if (const Enum enumeration = AsEnum(object)) {
      Line(out, "enum\t{}\t{}", Path(enumeration), ClassName(enumeration));
      for (const EnumValue& v : EnumValues(enumeration)) {
        Line(out, "value\t{}\t{}", v.name, v.value);
      }
    }
    return true;
  });
  return out;
}

}  // namespace cvap::ue
