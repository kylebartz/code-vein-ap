#include "build/build.hpp"

#include <windows.h>

#include <array>
#include <cstdint>
#include <cstring>

#include <gml/mod.hpp>

#include "build/scan.hpp"

namespace cvap::build {

namespace {

constexpr std::array kBuilds = {
    // exe SHA-256 8fa550fe00a8c28c8947a9511128c21924860be0bb4ebf5a09b8a6cf50e0e172
    Build{.name = "Steam 1.53.93354", .time_date_stamp = 0x5EB8B83C, .size_of_image = 0x161E5000},
};

// A signature and how to get from its match to the address it is for (signatures.inc).
enum class Resolve : std::uint8_t { none, rip32 };
struct Signature {
  const char* name;
  const char* pattern;
  int offset;
  Resolve resolve;
};

// Every signature in signatures.inc, as a field named after what it finds.
struct Signatures {
#define CVAP_SIGNATURE(name, description, pattern, offset, resolve) Signature name;
#define CVAP_EXPECT(name, build, rva)
#include "signatures.inc"
#undef CVAP_SIGNATURE
};
constexpr Signatures kSignatures = {
#define CVAP_SIGNATURE(name, description, pattern, offset, resolve) \
  .name = {description, pattern, offset, Resolve::resolve},
#include "signatures.inc"
#undef CVAP_SIGNATURE
#undef CVAP_EXPECT
};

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
  const std::uintptr_t at = hits[0] + sig.offset;
  const std::uintptr_t address = sig.resolve == Resolve::rip32 ? rip_target(at, 0, 4) : at;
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
  std::memcpy(static_cast<void*>(&value), reinterpret_cast<const void*>(address), sizeof value);
  return value;
}

// The game's main module.
Image main_module() {
  Image image;
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(GetModuleHandleW(nullptr));
  image.base = reinterpret_cast<std::uintptr_t>(dos);
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image.base + dos->e_lfanew);
  image.size = nt->OptionalHeader.SizeOfImage;
  const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
  for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
    if (section->Characteristics & IMAGE_SCN_MEM_EXECUTE) {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access) -- Win32's IMAGE_SECTION_HEADER
      const std::size_t size = section->Misc.VirtualSize;
      image.code.push_back({.start = image.base + section->VirtualAddress, .size = size});
    }
  }
  return image;
}

// Engine layouts, stock UE 4.18 and checked in the live game (research/engine.md).
constexpr int kNamesPerChunk = 16384;
constexpr std::size_t kNamesNumElements = 0x400, kNameEntryText = 0x10;
constexpr std::size_t kObjObjects = 0x10, kObjMax = 0x18, kObjNum = 0x1C, kObjItemSize = 0x18;
constexpr std::size_t kObjectName = 0x18, kProcessEventSlot = 0x3F;
// UEngine::Tick's vtable slot (UAppGameEngine overrides it and calls UGameEngine::Tick).
constexpr int kEngineTickSlot = 0x4D;

// The text of name `index`, or false if it can't be read. ASCII names only (enough to check).
bool name_text(const Engine& engine, int index, char* out, std::size_t size) {
  const auto names = read<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(engine.gnames));
  if (!readable(names, kNamesNumElements + 8) || index < 0 ||
      index >= read<int>(names + kNamesNumElements)) {
    return false;
  }
  const auto chunk =
      read<std::uintptr_t>(names + (8 * static_cast<std::size_t>(index / kNamesPerChunk)));
  if (!readable(chunk, std::size_t{kNamesPerChunk} * 8)) return false;
  const auto entry =
      read<std::uintptr_t>(chunk + (8 * static_cast<std::size_t>(index % kNamesPerChunk)));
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
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(GetModuleHandleW(nullptr));
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(reinterpret_cast<const char*>(dos) +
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
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(GetModuleHandleW(nullptr));
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
        reinterpret_cast<const char*>(dos) + dos->e_lfanew);
    host.error(
        "unknown game build (exe time stamp %08lx, image size %08lx): trying the known "
        "signatures",
        nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage);
  }
  const Image image = main_module();
  engine.gnames = reinterpret_cast<void**>(find(host, image, kSignatures.gnames));
  engine.guobjectarray = reinterpret_cast<void*>(find(host, image, kSignatures.guobjectarray));
  engine.process_event = reinterpret_cast<void*>(find(host, image, kSignatures.process_event));
  engine.process_event_slot = static_cast<int>(kProcessEventSlot);
  engine.engine_tick_slot = kEngineTickSlot;
  return engine.gnames && engine.guobjectarray && engine.process_event;
}

bool check_engine(const gml::mod::Host& host, const Engine& engine) {
  bool ok = true;
  std::array<char, 64> text{};

  const auto names = read<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(engine.gnames));
  if (!names) {
    host.info("check: no names yet (the engine has not started)");
    return false;
  }
  if (name_text(engine, 0, text.data(), text.size()) && std::strcmp(text.data(), "None") == 0) {
    host.info("check: names at %p, %d of them, name 0 is \"None\"", reinterpret_cast<void*>(names),
              read<int>(names + kNamesNumElements));
  } else {
    host.error("check: names at %p, but name 0 is not \"None\"", reinterpret_cast<void*>(names));
    return false;
  }

  const auto array = reinterpret_cast<std::uintptr_t>(engine.guobjectarray);
  const auto objects = read<std::uintptr_t>(array + kObjObjects);
  const int max = read<int>(array + kObjMax);
  const int num = read<int>(array + kObjNum);
  if (!readable(objects, kObjItemSize) || num <= 0 || num > max) {
    host.error("check: GUObjectArray has objects %p, %d of %d", reinterpret_cast<void*>(objects),
               num, max);
    return false;
  }
  const auto object0 = read<std::uintptr_t>(objects);
  if (readable(object0, kObjectName + 8) &&
      name_text(engine, read<int>(object0 + kObjectName), text.data(), text.size()) &&
      std::strcmp(text.data(), "/Script/CoreUObject") == 0) {
    host.info("check: %d objects (room for %d), object 0 is %s", num, max, text.data());
  } else {
    host.error("check: object 0 (%p) is not /Script/CoreUObject", reinterpret_cast<void*>(object0));
    ok = false;
  }

  // Object 1 is the class Object: its vtable is UObject's (UClass's), slot 0x3F a stub to the body.
  const auto object1 =
      readable(objects + kObjItemSize, 8) ? read<std::uintptr_t>(objects + kObjItemSize) : 0;
  const auto vtable = readable(object1, 8) ? read<std::uintptr_t>(object1) : 0;
  const auto slot = readable(vtable + (8 * kProcessEventSlot), 8)
                        ? read<std::uintptr_t>(vtable + (8 * kProcessEventSlot))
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
