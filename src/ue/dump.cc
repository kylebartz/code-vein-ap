// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/dump.h"

#include <windows.h>

#include <cstdint>
#include <format>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "base/error.h"
#include "base/memory.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::ue {

namespace {

using memory::Address;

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

void DumpStruct(std::string& out, Struct type) {
  const Class super = SuperClass(type);
  Line(out, "{}\t{}\t{}\t{}\t0x{:X}\t0x{:X}", IsClass(type) ? "class" : "struct", Path(type),
       ClassName(type), super ? Path(super) : "-", AsUnsigned(StructSize(type)),
       AsUnsigned(StructAlignment(type)));
}

void DumpFunction(std::string& out, Function f, Address image) {
  const FunctionInfo info = ReadFunctionInfo(f);
  // Func as the exe has it (a stub), as an RVA like the SDK's.
  Line(out, "func\t{}\t0x{:08X}\t0x{:X}\t{}\t0x{:X}", ObjectName(f), info.flags,
       AsUnsigned(info.parms_size), info.return_offset, info.func != 0 ? info.func - image : 0);
  for (const PropertyInfo& p : Properties(f)) DumpProperty(out, "param", p);
}

std::string Outcome(const std::string& problem) { return problem.empty() ? "ok" : problem; }

void DumpBind(std::string& out, const Bind& bind, Address image) {
  Line(out, "decl\t{}\t{}\t{}", bind.Name(),
       bind.TypeKind() == Bind::Kind::kClass ? "class" : "struct", Outcome(bind.Problem()));
  if (!bind.Type()) return;

  DumpStruct(out, bind.Type());
  for (const Member* member : bind.Members()) {
    Line(out, "decl\t{}\t{}\t{}", member->FullName(), member->Declared(),
         Outcome(member->Problem()));
    if (!member->Found()) continue;
    if (member->IsFunction()) {
      DumpFunction(out, Function(member->Found().Address()), image);
    } else {
      DumpProperty(out, "prop", Describe(Property(member->Found().Address())));
    }
  }
}

void DumpEnum(std::string& out, Enum enumeration) {
  Line(out, "enum\t{}\t{}", Path(enumeration), ClassName(enumeration));
  for (const EnumValue& v : EnumValues(enumeration)) Line(out, "value\t{}\t{}", v.name, v.value);
}

void DumpUsedEnum(std::string& out, const Declarations::UsedEnum& used) {
  Line(out, "decl\t{}\tenum\t{}", used.declaration->name, Outcome(used.problems));
  if (used.found) DumpEnum(out, used.found);
}

}  // namespace

std::string DumpTypes(GameThread game_thread) {
  const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
  std::string out;
  out.reserve(16 << 20);

  ForEachObject(game_thread, [&](Object object) {
    if (IsDefaultObject(object)) return true;
    if (const Struct type = AsStruct(object)) {
      DumpStruct(out, type);
      for (const PropertyInfo& p : Properties(type)) DumpProperty(out, "prop", p);
      for (const Function f : Functions(type)) DumpFunction(out, f, image);
    } else if (const Enum enumeration = AsEnum(object)) {
      DumpEnum(out, enumeration);
    }
    return true;
  });
  return out;
}

std::string DumpDeclarations(GameThread game_thread, std::span<Declarations* const> groups) {
  game_thread.Check();
  const memory::Address image = memory::AddressOf(GetModuleHandleW(nullptr));
  std::string out;
  for (const Declarations* group : groups) {
    const Result<void> ready = group->Ready();
    Line(out, "group\t{}\t{}", group->Name(), ready ? "ok" : ready.error().message);
    for (const Bind* bind : group->Binds()) DumpBind(out, *bind, image);
    for (const Declarations::UsedEnum& used : group->Enums()) DumpUsedEnum(out, used);
  }
  return out;
}

}  // namespace cvap::ue
