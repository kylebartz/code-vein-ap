#include "build/build.hpp"

#include <windows.h>

#include <cstring>
#include <iterator>

#include "build/scan.hpp"

namespace cvap::build {

namespace {

constexpr Build kBuilds[] = {
    // exe SHA-256 8fa550fe00a8c28c8947a9511128c21924860be0bb4ebf5a09b8a6cf50e0e172
    {"Steam 1.53.93354", 0x5EB8B83C, 0x161E5000},
};

// A signature and how to get from its match to the address it is for.
struct Signature {
  const char* name;
  const char* pattern;
  // >= 0: the match + `insn` is an instruction with a rip-relative operand (disp32 at `disp_at`,
  // `length` bytes long), and the address is its target. -1: the address is the match itself.
  int insn;
  int disp_at;
  int length;
};

// Steam 1.53.93354 (research/engine.md). Denuvo re-encoded the bodies in .code, so these differ
// from signatures for an MSVC build of UE 4.18.
constexpr Signature kGNames = {
    "GNames (FName::GetNames)",
    "48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 85 C0 0F 85 ?? ?? ?? ?? 38 05 ?? ?? ?? ?? 48 89 5C 24 20 "
    "74 ?? FF 15 ?? ?? ?? ?? 3B 05 ?? ?? ?? ?? 0F 94 D0 84 C0 75 ?? 4C 8D 0D ?? ?? ?? ?? 41 B8 ?? "
    "?? ?? ?? 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 4C 8D 0D ?? ?? ?? ?? 41 B8 "
    "?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? B9 08 04 00 00 E8",
    4, 3, 7};
constexpr Signature kGUObjectArray = {"GUObjectArray (UObjectBase::AddObject)",
                                      "45 31 C0 48 8D 0D ?? ?? ?? ?? 48 89 DA E8 ?? ?? ?? ?? 31 F6",
                                      3, 3, 7};
constexpr Signature kProcessEvent = {
    "UObject::ProcessEvent",
    "40 55 56 57 41 54 41 55 41 56 41 57 48 81 EC ?? ?? ?? ?? 48 8D 6C 24 ?? 48 89 9D ?? ?? ?? ?? "
    "48 8B 05 ?? ?? ?? ?? 48 31 E8 48 89 85 ?? ?? ?? ?? 48 63 59 0C",
    -1, 0, 0};

std::uintptr_t find(const gml::mod::Host& host, const Image& image, const Signature& sig) {
  Pattern pattern;
  if (!pattern.parse(sig.pattern)) {
    host.error("signature %s: malformed pattern", sig.name);
    return 0;
  }
  const auto hits = scan(image, pattern, 2);
  if (hits.size() != 1) {
    host.error("signature %s: %s", sig.name, hits.empty() ? "not found" : "more than one match");
    return 0;
  }
  const std::uintptr_t address =
      sig.insn < 0 ? hits[0] : rip_target(hits[0] + sig.insn, sig.disp_at, sig.length);
  host.info("signature %s: match at %p, address %p", sig.name, reinterpret_cast<void*>(hits[0]),
            reinterpret_cast<void*>(address));
  return address;
}

bool readable(std::uintptr_t address, std::size_t size) {
  if (!address) return false;
  MEMORY_BASIC_INFORMATION info;
  if (!VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof info)) return false;
  constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                              PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
  const auto end = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
  return info.State == MEM_COMMIT && (info.Protect & kReadable) && !(info.Protect & PAGE_GUARD) &&
         address + size <= end;
}

template <typename T>
T read(std::uintptr_t address) {
  T value;
  std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof value);
  return value;
}

// Engine layouts, stock UE 4.18 and checked in the live game (research/engine.md).
constexpr int kNamesPerChunk = 16384;
constexpr std::size_t kNamesNumElements = 0x400, kNameEntryText = 0x10;
constexpr std::size_t kObjObjects = 0x10, kObjMax = 0x18, kObjNum = 0x1C, kObjItemSize = 0x18;
constexpr std::size_t kObjectName = 0x18, kProcessEventSlot = 0x3F;

// The text of name `index`, or false if it can't be read. ASCII names only (enough to check).
bool name_text(const Engine& engine, int index, char* out, std::size_t size) {
  const auto names = read<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(engine.gnames));
  if (!readable(names, kNamesNumElements + 8) || index < 0 ||
      index >= read<int>(names + kNamesNumElements)) {
    return false;
  }
  const auto chunk = read<std::uintptr_t>(names + 8 * (index / kNamesPerChunk));
  if (!readable(chunk, kNamesPerChunk * 8)) return false;
  const auto entry = read<std::uintptr_t>(chunk + 8 * (index % kNamesPerChunk));
  if (!readable(entry, kNameEntryText + 1) || (read<int>(entry) & 1)) return false;
  std::size_t i = 0;
  for (; i + 1 < size && readable(entry + kNameEntryText + i, 1); ++i) {
    out[i] = read<char>(entry + kNameEntryText + i);
    if (!out[i]) return true;
  }
  out[i] = '\0';
  return true;
}

}  // namespace

const Build* detect() {
  auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(GetModuleHandleW(nullptr));
  auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(reinterpret_cast<const char*>(dos) +
                                                         dos->e_lfanew);
  for (const Build& build : kBuilds) {
    if (nt->FileHeader.TimeDateStamp == build.time_date_stamp &&
        nt->OptionalHeader.SizeOfImage == build.size_of_image) {
      return &build;
    }
  }
  return nullptr;
}

bool find_engine(const gml::mod::Host& host, Engine& engine) {
  if (const Build* build = detect()) {
    host.info("game build: %s", build->name);
  } else {
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(GetModuleHandleW(nullptr));
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(reinterpret_cast<const char*>(dos) +
                                                           dos->e_lfanew);
    host.error(
        "unknown game build (exe time stamp %08lx, image size %08lx): trying the known "
        "signatures",
        nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage);
  }
  const Image image = Image::main_module();
  engine.gnames = reinterpret_cast<void**>(find(host, image, kGNames));
  engine.guobjectarray = reinterpret_cast<void*>(find(host, image, kGUObjectArray));
  engine.process_event = reinterpret_cast<void*>(find(host, image, kProcessEvent));
  return engine.gnames && engine.guobjectarray && engine.process_event;
}

bool check_engine(const gml::mod::Host& host, const Engine& engine) {
  bool ok = true;
  char text[64];

  const auto names = read<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(engine.gnames));
  if (!names) {
    host.info("check: no names yet (the engine has not started)");
    return false;
  }
  if (name_text(engine, 0, text, sizeof text) && std::strcmp(text, "None") == 0) {
    host.info("check: names at %p, %d of them, name 0 is \"None\"", reinterpret_cast<void*>(names),
              read<int>(names + kNamesNumElements));
  } else {
    host.error("check: names at %p, but name 0 is not \"None\"", reinterpret_cast<void*>(names));
    return false;
  }

  const auto array = reinterpret_cast<std::uintptr_t>(engine.guobjectarray);
  const auto objects = read<std::uintptr_t>(array + kObjObjects);
  const int max = read<int>(array + kObjMax), num = read<int>(array + kObjNum);
  if (!readable(objects, kObjItemSize) || num <= 0 || num > max) {
    host.error("check: GUObjectArray has objects %p, %d of %d", reinterpret_cast<void*>(objects),
               num, max);
    return false;
  }
  const auto object0 = read<std::uintptr_t>(objects);
  if (readable(object0, kObjectName + 8) &&
      name_text(engine, read<int>(object0 + kObjectName), text, sizeof text) &&
      std::strcmp(text, "/Script/CoreUObject") == 0) {
    host.info("check: %d objects (room for %d), object 0 is %s", num, max, text);
  } else {
    host.error("check: object 0 (%p) is not /Script/CoreUObject", reinterpret_cast<void*>(object0));
    ok = false;
  }

  // Object 1 is the class Object: its vtable is UObject's (UClass's), slot 0x3F a stub to the body.
  const auto object1 =
      readable(objects + kObjItemSize, 8) ? read<std::uintptr_t>(objects + kObjItemSize) : 0;
  const auto vtable = readable(object1, 8) ? read<std::uintptr_t>(object1) : 0;
  const auto slot = readable(vtable + 8 * kProcessEventSlot, 8)
                        ? read<std::uintptr_t>(vtable + 8 * kProcessEventSlot)
                        : 0;
  const auto body = readable(slot, 5) ? follow_jmp(slot) : 0;
  if (body == reinterpret_cast<std::uintptr_t>(engine.process_event)) {
    host.info("check: vtable slot 0x3F holds %p, which jumps to ProcessEvent",
              reinterpret_cast<void*>(slot));
  } else {
    host.error("check: vtable slot 0x3F holds %p (to %p), not ProcessEvent",
               reinterpret_cast<void*>(slot), reinterpret_cast<void*>(body));
    ok = false;
  }
  return ok;
}

}  // namespace cvap::build
