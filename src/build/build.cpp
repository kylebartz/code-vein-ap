#include "build/build.hpp"

#include <windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <gml/mod.hpp>

#include "base/error.hpp"
#include "base/memory.hpp"
#include "build/scan.hpp"

namespace cvap::build {

namespace {

using memory::Address;
using memory::read;

constexpr std::array kBuilds = {
    // exe SHA-256 8fa550fe00a8c28c8947a9511128c21924860be0bb4ebf5a09b8a6cf50e0e172
    Build{.name = "Steam 1.53.93354", .time_date_stamp = 0x5EB8B83C, .size_of_image = 0x161E5000},
};

// A signature and how to get from its match to the address it is for (signatures.inc).
enum class Resolve : std::uint8_t { kNone, kRip32 };
struct Signature {
  const char* name;
  const char* pattern;
  int offset;
  Resolve resolve;
};

// signatures.inc names a resolve as sigscan.py and the Frida scripts read it; any other word
// fails to compile.
consteval Resolve resolve_from_word(std::string_view word) {
  if (word == "none") return Resolve::kNone;
  if (word == "rip32") return Resolve::kRip32;
  std::unreachable();
}

// Every signature in signatures.inc, as a field named after what it finds.
struct Signatures {
#define CVAP_SIGNATURE(name, description, pattern, offset, resolve) Signature name;
#define CVAP_EXPECT(name, build, rva)
#include "signatures.inc"
#undef CVAP_SIGNATURE
};
constexpr Signatures kSignatures = {
#define CVAP_SIGNATURE(name, description, pattern, offset, resolve) \
  .name = {description, pattern, offset, resolve_from_word(#resolve)},
#include "signatures.inc"
#undef CVAP_SIGNATURE
#undef CVAP_EXPECT
};

Result<Address> find(const gml::mod::Host& host, const Image& image, const Signature& sig) {
  Pattern pattern;
  if (!pattern.parse(sig.pattern))
    return fail(std::format("signature {}: malformed pattern", sig.name));

  const auto hits = scan(image, pattern, 2);
  if (hits.size() != 1) {
    return fail(std::format("signature {}: {}", sig.name,
                            hits.empty() ? "not found" : "more than one match"));
  }

  const Address at = hits[0] + static_cast<Address>(sig.offset);
  const Address address = sig.resolve == Resolve::kRip32 ? rip_target(at, 0, 4) : at;
  host.info("signature {}: match at {:016X}, address {:016X}", sig.name, hits[0], address);
  return address;
}

// The main module's PE headers.
struct Headers {
  Address base = 0;
  Address nt = 0;
  IMAGE_NT_HEADERS64 headers{};
};

Headers main_module_headers() {
  Headers h;
  h.base = memory::address(GetModuleHandleW(nullptr));
  h.nt = h.base + static_cast<Address>(read<IMAGE_DOS_HEADER>(h.base).e_lfanew);
  h.headers = read<IMAGE_NT_HEADERS64>(h.nt);
  return h;
}

// The game's main module.
Image main_module() {
  const Headers h = main_module_headers();
  Image image{.base = h.base, .size = h.headers.OptionalHeader.SizeOfImage, .code = {}};

  // The section table follows the optional header (IMAGE_FIRST_SECTION).
  const Address sections = h.nt + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
                           h.headers.FileHeader.SizeOfOptionalHeader;
  for (WORD i = 0; i < h.headers.FileHeader.NumberOfSections; ++i) {
    const auto section =
        read<IMAGE_SECTION_HEADER>(sections + (std::size_t{i} * sizeof(IMAGE_SECTION_HEADER)));
    if ((section.Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0) {
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access) -- Win32's IMAGE_SECTION_HEADER
      const std::size_t size = section.Misc.VirtualSize;
      image.code.push_back({.start = image.base + section.VirtualAddress, .size = size});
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
constexpr std::size_t kMaxNameLength = 63;  // enough to check

// The text of name `index`, or nothing if it can't be read. ASCII names only (enough to check).
// Guarded throughout: the addresses may be wrong, which is what the check is for.
std::optional<std::string> name_text(const Engine& engine, int index) {
  const std::optional<Address> names = memory::try_read<Address>(engine.gnames);
  if (!names || index < 0) return std::nullopt;
  const std::optional<int> count = memory::try_read<int>(*names + kNamesNumElements);
  if (!count || index >= *count) return std::nullopt;

  const std::optional<Address> chunk =
      memory::try_read<Address>(*names + (8 * static_cast<std::size_t>(index / kNamesPerChunk)));
  if (!chunk) return std::nullopt;
  const std::optional<Address> entry =
      memory::try_read<Address>(*chunk + (8 * static_cast<std::size_t>(index % kNamesPerChunk)));
  if (!entry) return std::nullopt;

  const std::optional<int> flags = memory::try_read<int>(*entry);
  if (!flags || (*flags & 1) != 0) return std::nullopt;
  return memory::try_read_string(*entry + kNameEntryText, kMaxNameLength);
}

Result<void> check_names(const gml::mod::Host& host, const Engine& engine, Address names) {
  if (name_text(engine, 0) != "None") {
    return fail(std::format("check: names at {:016X}, but name 0 is not \"None\"", names));
  }

  host.info("check: names at {:016X}, {} of them, name 0 is \"None\"", names,
            read<int>(names + kNamesNumElements));
  return {};
}

Result<void> check_objects(const gml::mod::Host& host, const Engine& engine, Address objects,
                           int num, int max) {
  const Address object0 = memory::try_read<Address>(objects).value_or(0);
  const std::optional<int> name0 = memory::try_read<int>(object0 + kObjectName);
  const std::optional<std::string> text = name0 ? name_text(engine, *name0) : std::nullopt;
  if (object0 == 0 || text != "/Script/CoreUObject") {
    return fail(std::format("check: object 0 ({:016X}) is not /Script/CoreUObject", object0));
  }

  host.info("check: {} objects (room for {}), object 0 is {}", num, max, *text);
  return {};
}

// Object 1 is the class Object: its vtable is UObject's (UClass's), slot 0x3F a stub to the body.
Result<void> check_process_event(const gml::mod::Host& host, const Engine& engine,
                                 Address objects) {
  const Address object1 = memory::try_read<Address>(objects + kObjItemSize).value_or(0);
  const Address vtable = memory::try_read<Address>(object1).value_or(0);
  const Address slot = memory::try_read<Address>(vtable + (8 * kProcessEventSlot)).value_or(0);
  const Address body = memory::checked_view(slot, 5).empty() ? 0 : follow_jmp(slot);
  if (object1 == 0 || vtable == 0 || body != engine.process_event) {
    return fail(std::format("check: vtable slot 0x3F holds {:016X} (to {:016X}), not ProcessEvent",
                            slot, body));
  }

  host.info("check: vtable slot 0x3F holds {:016X}, which jumps to ProcessEvent", slot);
  return {};
}

// Both errors, or the one there is.
Result<void> both(const Result<void>& first, const Result<void>& second) {
  if (first && second) return {};
  if (!first && !second) return fail(first.error().message + "; " + second.error().message);
  return first ? second : first;
}

}  // namespace

const Build* detect() {
  const IMAGE_NT_HEADERS64 nt = main_module_headers().headers;
  for (const Build& build : kBuilds) {
    if (nt.FileHeader.TimeDateStamp == build.time_date_stamp &&
        nt.OptionalHeader.SizeOfImage == build.size_of_image) {
      return &build;
    }
  }
  return nullptr;
}

Result<Engine> find_engine(const gml::mod::Host& host) {
  const Image image = main_module();
  host.info("game image at {:016X}, {} bytes", image.base, image.size);

  if (const Build* build = detect()) {
    host.info("game build: {}", build->name);
  } else {
    const IMAGE_NT_HEADERS64 nt = main_module_headers().headers;
    host.error(
        "unknown game build (exe time stamp {:08x}, image size {:08x}): trying the known "
        "signatures",
        nt.FileHeader.TimeDateStamp, nt.OptionalHeader.SizeOfImage);
  }

  const Result<Address> gnames = find(host, image, kSignatures.gnames);
  const Result<Address> guobjectarray = find(host, image, kSignatures.guobjectarray);
  const Result<Address> process_event = find(host, image, kSignatures.process_event);
  std::string missing;
  for (const Result<Address>* found : {&gnames, &guobjectarray, &process_event}) {
    if (!*found) missing += (missing.empty() ? "" : "; ") + found->error().message;
  }
  if (!missing.empty()) return fail(missing);

  return Engine{.gnames = *gnames,
                .guobjectarray = *guobjectarray,
                .process_event = *process_event,
                .process_event_slot = static_cast<int>(kProcessEventSlot),
                .engine_tick_slot = kEngineTickSlot};
}

Result<bool> check_engine(const gml::mod::Host& host, const Engine& engine) {
  const Address names = memory::try_read<Address>(engine.gnames).value_or(0);
  if (names == 0) {
    host.info("check: no names yet (the engine has not started)");
    return false;
  }
  if (Result<void> checked = check_names(host, engine, names); !checked) {
    return std::unexpected(checked.error());
  }

  const Address array = engine.guobjectarray;
  const Address objects = memory::try_read<Address>(array + kObjObjects).value_or(0);
  const int max = memory::try_read<int>(array + kObjMax).value_or(0);
  const int num = memory::try_read<int>(array + kObjNum).value_or(0);
  if (memory::checked_view(objects, kObjItemSize).empty() || num <= 0 || num > max) {
    return fail(
        std::format("check: GUObjectArray has objects {:016X}, {} of {}", objects, num, max));
  }
  const Result<void> objects_checked = check_objects(host, engine, objects, num, max);
  const Result<void> checked = both(objects_checked, check_process_event(host, engine, objects));
  if (!checked) return std::unexpected(checked.error());
  return true;
}

}  // namespace cvap::build
