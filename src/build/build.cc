// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "build/build.h"

#include <windows.h>
#include <shlobj.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#include "build/scan.h"

namespace cvap::build {

namespace {

using memory::Address;
using memory::Read;

constexpr std::array kBuilds = {
    // exe SHA-256 8fa550fe00a8c28c8947a9511128c21924860be0bb4ebf5a09b8a6cf50e0e172
    Build{.name = "Steam 1.53.93354", .time_date_stamp = 0x5EB8B83C, .size_of_image = 0x161E5000},
};

// A signature and how to get from its match to the address it is for (signatures.inc).
struct Signature {
  const char* name;
  const char* pattern;
  int offset;
  Resolve resolve;
};

// A native function's implementation: the pattern in its thunk that leads to it.
struct Implementation {
  const char* function;  // "Class:Function"
  const char* pattern;
  int offset;
  Resolve resolve;
  std::size_t within;
};

// Every signature in signatures.inc, as a field named after what it finds, and every
// implementation, in a table by function. The lists are shared with tools/sigscan.py and the Frida
// scripts, so they are X-macros: one macro call per entry.
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_EXPECT(name, build, rva)
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_THUNK(name, build, rva)
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_VTABLE(name, build, rva)
struct Signatures {
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_SIGNATURE(name, description, pattern, offset, resolve) \
  Signature name{description, pattern, offset, Resolve::resolve};
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_IMPLEMENTATION(name, function, pattern, offset, resolve, within)
#include "build/signatures.inc"
#undef CVAP_SIGNATURE
#undef CVAP_IMPLEMENTATION
};
constexpr Signatures kSignatures;

constexpr std::array kImplementations = {
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_SIGNATURE(name, description, pattern, offset, resolve)
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_IMPLEMENTATION(name, function, pattern, offset, resolve, within) \
  Implementation{function, pattern, offset, Resolve::resolve, within},
#include "build/signatures.inc"  // NOLINT(build/include) -- the second X-macro over it
#undef CVAP_SIGNATURE
#undef CVAP_IMPLEMENTATION
};
#undef CVAP_EXPECT

#ifdef CVAP_DEV
struct ExpectedSignature {
  std::string_view name;
  std::string_view build;
  Address rva;
};

constexpr std::array kExpectedSignatures = {
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_SIGNATURE(name, description, pattern, offset, resolve)
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_IMPLEMENTATION(name, function, pattern, offset, resolve, within)
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage) -- the X-macro over signatures.inc
#define CVAP_EXPECT(name, build, rva) ExpectedSignature{#name, build, rva},
#include "build/signatures.inc"  // NOLINT(build/include) -- the expectations X-macro
#undef CVAP_SIGNATURE
#undef CVAP_IMPLEMENTATION
#undef CVAP_EXPECT
};
#endif

#undef CVAP_THUNK
#undef CVAP_VTABLE

Result<Address> Find(const gml::mod::Host& host, const Image& image, const Signature& sig) {
  Pattern pattern;
  if (!pattern.Parse(sig.pattern)) {
    return Fail(std::format("signature {}: malformed pattern", sig.name));
  }

  if (sig.resolve == Resolve::kVtable) {
    return Fail(std::format("signature {}: kVtable is for an implementation only", sig.name));
  }

  const auto hits = Scan(image, pattern, 2);
  if (hits.size() != 1) {
    return Fail(std::format("signature {}: {}", sig.name,
                            hits.empty() ? "not found" : "more than one match"));
  }

  const Address address = Resolved(hits[0], sig.offset, sig.resolve);
  host.Info("signature {}: match at {:016X}, address {:016X}", sig.name, hits[0], address);
  return address;
}

// The main module's PE headers.
struct Headers {
  Address base = 0;
  Address nt = 0;
  IMAGE_NT_HEADERS64 headers{};
};

Headers MainModuleHeaders() {
  Headers h;
  h.base = memory::AddressOf(GetModuleHandleW(nullptr));
  h.nt = h.base + static_cast<Address>(Read<IMAGE_DOS_HEADER>(h.base).e_lfanew);
  h.headers = Read<IMAGE_NT_HEADERS64>(h.nt);
  return h;
}

// The game's main module.
Image MainModule() {
  const Headers h = MainModuleHeaders();
  Image image{.base = h.base, .size = h.headers.OptionalHeader.SizeOfImage, .code = {}};

  // The section table follows the optional header (IMAGE_FIRST_SECTION).
  const Address sections = h.nt + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
                           h.headers.FileHeader.SizeOfOptionalHeader;
  for (WORD i = 0; i < h.headers.FileHeader.NumberOfSections; ++i) {
    const auto section =
        Read<IMAGE_SECTION_HEADER>(sections + (std::size_t{i} * sizeof(IMAGE_SECTION_HEADER)));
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
constexpr std::size_t kNamesNumElements = 0x400;
constexpr std::size_t kNameEntryText = 0x10;
constexpr std::size_t kObjObjects = 0x10;
constexpr std::size_t kObjMax = 0x18;
constexpr std::size_t kObjNum = 0x1C;
constexpr std::size_t kObjItemSize = 0x18;
constexpr std::size_t kObjectName = 0x18;
constexpr std::size_t kProcessEventSlot = 0x3F;
// UEngine::Tick's vtable slot (UAppGameEngine overrides it and calls UGameEngine::Tick).
constexpr int kEngineTickSlot = 0x4D;
constexpr std::size_t kMaxNameLength = 63;  // enough to check

// The text of name `index`, or nothing if it can't be read. ASCII names only (enough to check).
// Guarded throughout: the addresses may be wrong, which is what the check is for.
std::optional<std::string> NameText(const Engine& engine, int index) {
  const std::optional<Address> names = memory::TryRead<Address>(engine.gnames);
  if (!names || index < 0) return std::nullopt;
  const std::optional<int> count = memory::TryRead<int>(*names + kNamesNumElements);
  if (!count || index >= *count) return std::nullopt;

  const std::optional<Address> chunk =
      memory::TryRead<Address>(*names + (8 * static_cast<std::size_t>(index / kNamesPerChunk)));
  if (!chunk) return std::nullopt;
  const std::optional<Address> entry =
      memory::TryRead<Address>(*chunk + (8 * static_cast<std::size_t>(index % kNamesPerChunk)));
  if (!entry) return std::nullopt;

  const std::optional<int> flags = memory::TryRead<int>(*entry);
  if (!flags || (*flags & 1) != 0) return std::nullopt;
  return memory::TryReadString(*entry + kNameEntryText, kMaxNameLength);
}

Result<void> CheckNames(const gml::mod::Host& host, const Engine& engine, Address names) {
  if (NameText(engine, 0) != "None") {
    return Fail(std::format("check: names at {:016X}, but name 0 is not \"None\"", names));
  }

  host.Info("check: names at {:016X}, {} of them, name 0 is \"None\"", names,
            Read<int>(names + kNamesNumElements));
  return {};
}

Result<void> CheckObjects(const gml::mod::Host& host, const Engine& engine, Address objects,
                          int num, int max) {
  const Address object0 = memory::TryRead<Address>(objects).value_or(0);
  const std::optional<int> name0 = memory::TryRead<int>(object0 + kObjectName);
  const std::optional<std::string> text = name0 ? NameText(engine, *name0) : std::nullopt;
  if (object0 == 0 || text != "/Script/CoreUObject") {
    return Fail(std::format("check: object 0 ({:016X}) is not /Script/CoreUObject", object0));
  }

  host.Info("check: {} objects (room for {}), object 0 is {}", num, max, *text);
  return {};
}

// Object 1 is the class Object: its vtable is UObject's (UClass's), slot 0x3F a stub to the body.
Result<void> CheckProcessEvent(const gml::mod::Host& host, const Engine& engine, Address objects) {
  const Address object1 = memory::TryRead<Address>(objects + kObjItemSize).value_or(0);
  const Address vtable = memory::TryRead<Address>(object1).value_or(0);
  const Address slot = memory::TryRead<Address>(vtable + (8 * kProcessEventSlot)).value_or(0);
  const Address body = memory::CheckedView(slot, 5).empty() ? 0 : FollowJmp(slot);
  if (object1 == 0 || vtable == 0 || body != engine.process_event) {
    return Fail(std::format("check: vtable slot 0x3F holds {:016X} (to {:016X}), not ProcessEvent",
                            slot, body));
  }

  host.Info("check: vtable slot 0x3F holds {:016X}, which jumps to ProcessEvent", slot);
  return {};
}

// Both errors, or the one there is.
Result<void> Both(const Result<void>& first, const Result<void>& second) {
  if (first && second) return {};
  if (!first && !second) return Fail(first.error().message + "; " + second.error().message);
  return first ? second : first;
}

}  // namespace

const Build* Detect() {
  const IMAGE_NT_HEADERS64 nt = MainModuleHeaders().headers;
  for (const Build& build : kBuilds) {
    if (nt.FileHeader.TimeDateStamp == build.time_date_stamp &&
        nt.OptionalHeader.SizeOfImage == build.size_of_image) {
      return &build;
    }
  }
  return nullptr;
}

namespace {
// Steam 1.53.93354 SDK vtables (research/native-ui.md, "Label assignment check").
// The entry may be an E9 stub. The signature identifies the body independently.
struct LabelSlot {
  std::string_view operation;
  Address table;
  Address offset;
  Address entry;
  Signature body;
};

constexpr Address kTextTable = 0x3108cf0;
constexpr std::array kLabelSlots = {
    LabelSlot{.operation = "initialize",
              .table = kTextTable,
              .offset = 0x2d8,
              .entry = 0xec4750,
              .body = kSignatures.text_initialize},
    LabelSlot{.operation = "destroy",
              .table = kTextTable,
              .offset = 0x2d0,
              .entry = 0xeb7890,
              .body = kSignatures.text_destroy},
    LabelSlot{.operation = "copy",
              .table = kTextTable,
              .offset = 0x2a8,
              .entry = 0xe96960,
              .body = kSignatures.property_copy},
    LabelSlot{.operation = "assign",
              .table = kTextTable,
              .offset = 0x298,
              .entry = 0xeb5d70,
              .body = kSignatures.text_copy},
    LabelSlot{.operation = "set",
              .table = 0x30e26c0,
              .offset = 0x328,
              .entry = 0xea10b0,
              .body = kSignatures.object_set},
};

// Populated on the loader thread before installing the command. No writes after startup.
std::array<Address, kLabelSlots.size()> label_bodies{};

Address LabelEntry(Address base, const LabelSlot& slot, Address body) {
  const auto entry = memory::TryRead<Address>(base + slot.table + slot.offset);
  if (!entry || *entry != base + slot.entry || FollowJmp(*entry) != body) return 0;
  return *entry;
}
}  // namespace

Result<void> CheckLabelMethods(const gml::mod::Host& host) {
  if (Detect() != &kBuilds.front()) return Fail("unsupported build for pickup labels");

  const Image image = MainModule();
  for (std::size_t i = 0; i < kLabelSlots.size(); ++i) {
    const auto& slot = kLabelSlots.at(i);
    const auto found = Find(host, image, slot.body);
    if (!found) return std::unexpected(found.error());
    if (LabelEntry(image.base, slot, *found) == 0) {
      return Fail(std::format("unexpected label method for {}", slot.operation));
    }
    label_bodies.at(i) = *found;
  }
  return {};
}

Address FindLabelMethod(Address table, std::string_view operation) {
  const Address base = MainModuleHeaders().base;
  Address selected = 0;
  for (std::size_t i = 0; i < kLabelSlots.size(); ++i) {
    const auto& slot = kLabelSlots.at(i);
    if (table != base + slot.table) continue;
    // CopySingleValue calls the text property's nontrivial assignment.
    const auto entry = LabelEntry(base, slot, label_bodies.at(i));
    if (entry == 0) return 0;
    if (operation == slot.operation) selected = entry;
  }
  return selected;
}

#ifdef CVAP_DEV
namespace {
// Steam 1.53.93354 UStrProperty table (the Dumper-7 idmap's UStrProperty_VFT), at the text table's
// lifetime slots (research/connection-ui.md, "Text entry and ownership"). Checked apart from the
// label slots: a draft slot that fails leaves pickup labels as they were.
constexpr Address kStringTable = 0x30f63b8;
constexpr std::array kDraftSlots = {
    LabelSlot{.operation = "initialize",
              .table = kStringTable,
              .offset = 0x2d8,
              .entry = 0xe9c650,
              .body = kSignatures.string_initialize},
    LabelSlot{.operation = "destroy",
              .table = kStringTable,
              .offset = 0x2d0,
              .entry = 0xe68010,
              .body = kSignatures.string_destroy},
};

// Zero until CheckDraftMethods passed for every slot, so an unchecked slot is unsupported.
std::array<Address, kDraftSlots.size()> draft_bodies{};
}  // namespace

Result<void> CheckDraftMethods(const gml::mod::Host& host) {
  if (Detect() != &kBuilds.front()) return Fail("unsupported build for draft text");

  const Image image = MainModule();
  std::array<Address, kDraftSlots.size()> found{};
  for (std::size_t i = 0; i < kDraftSlots.size(); ++i) {
    const auto& slot = kDraftSlots.at(i);
    const auto body = Find(host, image, slot.body);
    if (!body) return std::unexpected(body.error());
    if (LabelEntry(image.base, slot, *body) == 0) {
      return Fail(std::format("unexpected draft method for string {}", slot.operation));
    }
    found.at(i) = *body;
  }
  draft_bodies = found;
  return {};
}

Address FindDraftMethod(Address table, std::string_view operation) {
  if (operation != "initialize" && operation != "destroy") return 0;
  const Address base = MainModuleHeaders().base;
  // The text slots are the label finder's; the draft finder only reads them.
  if (table == base + kTextTable) return FindLabelMethod(table, operation);
  Address selected = 0;
  for (std::size_t i = 0; i < kDraftSlots.size(); ++i) {
    const auto& slot = kDraftSlots.at(i);
    if (table != base + slot.table) continue;
    const auto entry = LabelEntry(base, slot, draft_bodies.at(i));
    if (entry == 0) return 0;
    if (operation == slot.operation) selected = entry;
  }
  return selected;
}

Result<ButtonHandlers> FindButtonHandlers(const gml::mod::Host& host) {
  if (Detect() != &kBuilds.front()) return Fail("unknown UButton calling convention");
  const Image image = MainModule();
  const auto pressed = Find(host, image, kSignatures.button_pressed);
  if (!pressed) return std::unexpected(pressed.error());
  const auto released = Find(host, image, kSignatures.button_released);
  if (!released) return std::unexpected(released.error());
  const auto clicked = Find(host, image, kSignatures.button_clicked);
  if (!clicked) return std::unexpected(clicked.error());

  if (*pressed != ExpectedAddress("button_pressed") ||
      *released != ExpectedAddress("button_released") ||
      *clicked != ExpectedAddress("button_clicked")) {
    return Fail("unexpected UButton handler address");
  }
  return ButtonHandlers{.pressed = *pressed, .released = *released, .clicked = *clicked};
}

std::optional<Address> ExpectedAddress(std::string_view name) {
  const Build* build = Detect();
  if (build == nullptr) return std::nullopt;
  for (const ExpectedSignature& signature : kExpectedSignatures) {
    if (signature.name == name && signature.build == build->name) {
      return memory::AddressOf(GetModuleHandleW(nullptr)) + signature.rva;
    }
  }
  return std::nullopt;
}
#endif

Result<Engine> FindEngine(const gml::mod::Host& host) {
  const Image image = MainModule();
  host.Info("game image at {:016X}, {} bytes", image.base, image.size);

  if (const Build* build = Detect()) {
    host.Info("game build: {}", build->name);
  } else {
    const IMAGE_NT_HEADERS64 nt = MainModuleHeaders().headers;
    host.Error(
        "unknown game build (exe time stamp {:08x}, image size {:08x}): trying the known "
        "signatures",
        nt.FileHeader.TimeDateStamp, nt.OptionalHeader.SizeOfImage);
  }

  const Result<Address> gnames = Find(host, image, kSignatures.gnames);
  const Result<Address> guobjectarray = Find(host, image, kSignatures.guobjectarray);
  const Result<Address> process_event = Find(host, image, kSignatures.process_event);
  std::string missing;
  for (const Result<Address>* found : {&gnames, &guobjectarray, &process_event}) {
    if (!*found) missing += (missing.empty() ? "" : "; ") + found->error().message;
  }
  if (!missing.empty()) return Fail(missing);

  return Engine{.gnames = *gnames,
                .guobjectarray = *guobjectarray,
                .process_event = *process_event,
                .process_event_slot = static_cast<int>(kProcessEventSlot),
                .engine_tick_slot = kEngineTickSlot};
}

// Set at init before the save hooks can run.
static Address character_slot_offset = 0;
static Address character_save_task = 0;

Result<std::filesystem::path> FindSaveDirectory() {
  // Only Steam's path is established (research/save.md).
  if (Detect() != &kBuilds.front()) return Fail("the save directory is unknown on this build");

  PWSTR raw = nullptr;
  const HRESULT found = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &raw);
  const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, &CoTaskMemFree);
  if (FAILED(found) || !path) return Fail("cannot find the Code Vein save directory");
  return std::filesystem::path(path.get()) / "CodeVein" / "Saved" / "SaveGames";
}

Result<std::filesystem::path> FindPickupTexturePak() {
  // Only Steam's layout is established: the exe in CodeVein/Binaries/Win64, the paks in
  // CodeVein/Content/Paks.
  if (Detect() != &kBuilds.front()) return Fail("the pak folder is unknown on this build");
  std::array<wchar_t, MAX_PATH> exe{};
  const DWORD length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
  if (length == 0 || length == exe.size()) return Fail("cannot find the game's executable");
  auto pak = std::filesystem::path(exe.data()).parent_path().parent_path().parent_path() /
             "Content" / "Paks" / "CodeVeinAP-WindowsNoEditor.pak";
  std::error_code error;
  if (!std::filesystem::is_regular_file(pak, error)) {
    return Fail("install CodeVeinAP-WindowsNoEditor.pak in CodeVein/Content/Paks and restart");
  }
  return pak;
}

Result<void> FindCharacterSlot(const gml::mod::Host& host) {
  const auto displacement = Find(host, MainModule(), kSignatures.character_slot);
  if (!displacement) return std::unexpected(displacement.error());
  const auto offset = memory::TryRead<int32_t>(*displacement);
  if (!offset || *offset <= 0) return Fail("the active character slot displacement is invalid");
  character_slot_offset = static_cast<Address>(*offset);
  return {};
}

Result<int32_t> ReadCharacterSlot(Address manager) {
  if (character_slot_offset == 0) return Fail("the active character slot was not resolved");
  const auto slot = memory::TryRead<int32_t>(manager + character_slot_offset);
  if (!slot || *slot < 0) return Fail("there is no active character save slot");
  return *slot;
}

Result<void> FindCharacterSaveTask(const gml::mod::Host& host) {
  const auto found = Find(host, MainModule(), kSignatures.character_save_task);
  if (!found) return std::unexpected(found.error());
  if (memory::CheckedView(*found, sizeof(Address)).empty()) {
    return Fail("cannot read the native character save task");
  }
  character_save_task = *found;
  return {};
}

Result<bool> CharacterSaveActive() {
  if (character_save_task == 0) return Fail("the native character save task was not resolved");
  // The signature gives the address of a readable cell in the loaded game image.
  return memory::Read<Address>(character_save_task) != 0;
}

Result<Address> FindReceiveHit(const gml::mod::Host& host) {
  if (Detect() != &kBuilds.front()) return Fail("unknown ReceiveHit calling convention");
  return Find(host, MainModule(), kSignatures.receive_hit);
}

Result<Address> FindTradeItemRow(const gml::mod::Host& host) {
  return Find(host, MainModule(), kSignatures.trade_item_row);
}

Result<Address> FindImplementation(std::string_view function, Address thunk, Address vtable) {
  for (const Implementation& implementation : kImplementations) {
    if (function != implementation.function) continue;
    Pattern pattern;
    if (!pattern.Parse(implementation.pattern)) {
      return Fail(std::format("{}: malformed pattern", function));
    }
    const Result<Address> found =
        FindInThunk(thunk, implementation.within, pattern, implementation.offset,
                    implementation.resolve, vtable);
    if (!found) {
      return Fail(std::format("{}'s implementation: {}", function, found.error().message));
    }
    return found;
  }
  return Fail(
      std::format("{}: no pattern in signatures.inc leads to its implementation", function));
}

Result<bool> CheckEngine(const gml::mod::Host& host, const Engine& engine) {
  const Address names = memory::TryRead<Address>(engine.gnames).value_or(0);
  if (names == 0) {
    host.Info("check: no names yet (the engine has not started)");
    return false;
  }
  if (Result<void> checked = CheckNames(host, engine, names); !checked) {
    return std::unexpected(checked.error());
  }

  const Address array = engine.guobjectarray;
  const Address objects = memory::TryRead<Address>(array + kObjObjects).value_or(0);
  const int max = memory::TryRead<int>(array + kObjMax).value_or(0);
  const int num = memory::TryRead<int>(array + kObjNum).value_or(0);
  if (memory::CheckedView(objects, kObjItemSize).empty() || num <= 0 || num > max) {
    return Fail(
        std::format("check: GUObjectArray has objects {:016X}, {} of {}", objects, num, max));
  }
  const Result<void> objects_checked = CheckObjects(host, engine, objects, num, max);
  const Result<void> checked = Both(objects_checked, CheckProcessEvent(host, engine, objects));
  if (!checked) return std::unexpected(checked.error());
  return true;
}

}  // namespace cvap::build
