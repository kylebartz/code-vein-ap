// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The game's editor natives on a fake engine: an opted-in read goes through the production reader
// (ue/text_read.h) with dummy text only, and the mod's own natives never read.
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/fake_game_thread.h"
#include "cv/modules.h"
#include "cv/settings_editor.h"
#include "support/fake_memory.h"
#include "ue/declare.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/text_read.h"
#include "ue/ue.h"

namespace cvap::cv {
namespace {
using memory::Address;
using test::FakeEngine;

// EPropertyFlags and EFunctionFlags (UE 4.18), as the Steam 1.53.93354 SDK gives these frames
// (research/connection-ui.md, "Text entry and ownership").
constexpr uint64_t kConstParm = 0x2;
constexpr uint64_t kParm = 0x80;
constexpr uint64_t kOutParm = 0x100;
constexpr uint64_t kZeroConstructor = 0x200;
constexpr uint64_t kReturnParm = 0x400;
constexpr uint64_t kReferenceParm = 0x8000000;
constexpr uint32_t kNative = 0x400;
constexpr uint32_t kNativeStatic = 0x400 | 0x2000;
// Two whole bools inside the fake box (their Steam offsets are past the fake's size).
constexpr int32_t kIsPassword = 0x80;
constexpr int32_t kIsReadOnly = 0x81;

constexpr std::u16string_view kDummy = u"dummy-secret";
// The box's text and the initializer's empty text, as their two pointers.
constexpr Address kBoxData = 0xB0C5, kBoxReference = 0xB0C6;
constexpr Address kEmptyData = 0xE0, kEmptyReference = 0xE1;

struct Engine;
Engine* active = nullptr;

// A Settings box and the text library on a fake engine; what ran, in order.
struct Engine {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address thunk = memory.Allocate(16);
  Address vtable = memory.Allocate(std::size_t{0x40} * 8);
  Address text_table = memory.Allocate(8), string_table = memory.Allocate(8);
  Address bools = fake.PropertyClass("BoolProperty");
  Address text_type = fake.PropertyClass("TextProperty");
  Address str_type = fake.PropertyClass("StrProperty");
  Address box_class = 0, app_class = 0, library_class = 0;
  Address set_read_only = 0, get_text = 0, convert = 0;
  Address box = 0, plain_box = 0, tree = 0;
  Address buffer = 0;

  std::vector<std::string> log;
  int texts = 0, strings = 0;

  // Without `with_conversion`, KismetTextLibrary has no Conv_TextToString.
  explicit Engine(bool with_conversion = true) {
    active = this;
    ue::SetGlobals(fake.Globals());
    memory.Write(vtable + (Address{0x3F} * 8), &ProcessEvent);
    AddBox();
    AddLibrary(with_conversion);
    std::u16string units(kDummy);
    units.push_back(u'\0');
    buffer = memory.Allocate(units.size() * 2);
    memory.WriteBytes(buffer, std::as_bytes(std::span(units)));
  }
  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;
  Engine(Engine&&) = delete;
  Engine& operator=(Engine&&) = delete;
  ~Engine() {
    ue::SetTextReadFinder(nullptr);
    active = nullptr;
  }

  Address Object(std::string_view name, Address cls, int32_t flags = 0) {
    const Address object = fake.AddObject(name, cls, 0, flags);
    memory.Write(object, vtable);
    return object;
  }

  Address Bool(Address owner, std::string_view name, int32_t offset, uint64_t flags = 0) {
    const Address property = fake.AddProperty(owner, name, bools, offset, 1, flags);
    memory.Write<uint8_t>(property + FakeEngine::kBoolFieldMask, 0xFF);
    return property;
  }

  void AddBox() {
    box_class = fake.MakeClass("EditableTextBox", fake.ObjectClass(), 0x100);
    Bool(box_class, "IsPassword", kIsPassword);
    Bool(box_class, "IsReadOnly", kIsReadOnly);
    set_read_only = fake.AddFunction(box_class, "SetIsReadOnly", kNative, 1, 0xFFFF, thunk);
    Bool(set_read_only, "bReadOnly", 0, kParm);
    get_text = fake.AddFunction(box_class, "GetText", kNative, 24, 0, thunk);
    memory.Write(
        fake.AddProperty(get_text, "ReturnValue", text_type, 0, 24, kParm | kOutParm | kReturnParm),
        text_table);
    app_class = fake.MakeClass("AppEditableTextBox", box_class, 0x100);
    tree = Object("WidgetTree_0", fake.ObjectClass());
    box = Object("AppEditableTextBox_0", app_class);
    plain_box = Object("EditableTextBox_0", box_class);
  }

  void AddLibrary(bool with_conversion) {
    library_class = fake.MakeClass("KismetTextLibrary", fake.ObjectClass());
    Object("Default__KismetTextLibrary", library_class, FakeEngine::kRfClassDefaultObject);
    if (!with_conversion) return;
    convert = fake.AddFunction(library_class, "Conv_TextToString", kNativeStatic, 40, 24, thunk);
    memory.Write(fake.AddProperty(convert, "InText", text_type, 0, 24,
                                  kConstParm | kParm | kOutParm | kReferenceParm),
                 text_table);
    memory.Write(fake.AddProperty(convert, "ReturnValue", str_type, 24, 16,
                                  kParm | kOutParm | kZeroConstructor | kReturnParm),
                 string_table);
  }

  // Resolves the editor's declarations and `other`, which shares none of them.
  static std::vector<std::string> Resolve(ue::GameThread thread, ue::Declarations& other) {
    std::array groups = {&SettingsEditorDeclarations(), &other};
    std::vector<std::string> errors;
    for (const Error& error : ue::Resolve(thread, groups).errors) errors.push_back(error.message);
    return errors;
  }

  [[nodiscard]] static EditorBox Box(Address widget) {
    return {.widget = ue::Object(widget), .index = ue::ObjectIndex(ue::Object(widget))};
  }

  void CheckReleased() const {
    CHECK_EQ(texts, 0);
    CHECK_EQ(strings, 0);
  }

  // The checked property methods: text and string initialize and destroy.
  static Address Find(Address table, std::string_view operation) {
    if (table == active->text_table) {
      if (operation == "initialize") return std::bit_cast<Address>(&TextInit);
      if (operation == "destroy") return std::bit_cast<Address>(&TextDestroy);
    }
    if (table == active->string_table) {
      if (operation == "initialize") return std::bit_cast<Address>(&StringInit);
      if (operation == "destroy") return std::bit_cast<Address>(&StringDestroy);
    }
    return 0;
  }

  static void TextInit(Address /*property*/, Address value) {
    active->log.emplace_back("init text");
    ++active->texts;
    const std::array empty{kEmptyData, kEmptyReference};
    std::memcpy(memory::Pointer(value), empty.data(), sizeof(empty));
  }
  static void TextDestroy(Address /*property*/, Address /*value*/) {
    active->log.emplace_back("destroy text");
    --active->texts;
  }
  static void StringInit(Address /*property*/, Address value) {
    active->log.emplace_back("init string");
    ++active->strings;
    std::memset(memory::Pointer(value), 0, 16);
  }
  static void StringDestroy(Address /*property*/, Address /*value*/) {
    active->log.emplace_back("destroy string");
    --active->strings;
  }

  // SetIsReadOnly stores its argument; GetText swaps the box's text into the initialized slot;
  // Conv_TextToString moves the dummy string into its zeroed slot.
  static void ProcessEvent(Address object, Address function, void* params) {
    auto* frame = static_cast<std::byte*>(params);
    if (function == active->set_read_only) {
      active->log.emplace_back("set read-only");
      active->memory.Write<uint8_t>(object + kIsReadOnly, static_cast<uint8_t>(*frame));
      return;
    }
    if (function == active->get_text) {
      active->log.emplace_back("get text");
      const std::array text{kBoxData, kBoxReference};
      std::memcpy(frame, text.data(), sizeof(text));
      return;
    }
    REQUIRE_EQ(function, active->convert);
    active->log.emplace_back("to string");
    const std::span bytes(frame, 40);
    const auto units = static_cast<int32_t>(kDummy.size() + 1);
    const auto result = bytes.subspan(24, 16);
    std::memcpy(result.data(), &active->buffer, sizeof(Address));
    std::memcpy(result.subspan(8).data(), &units, sizeof(units));
    std::memcpy(result.subspan(12).data(), &units, sizeof(units));
  }
};

// A group beside the editor's that shares none of its declarations.
struct Other {
  ue::Declarations group{"other"};
  ue::Bind object{group, "Object"};
};

TEST_CASE("an opted-in read copies a box's dummy text through the reader and releases it") {
  Engine t;
  Other other;
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(Engine::Resolve(thread, other.group).empty());
    ue::SetTextReadFinder(&Engine::Find);
    auto& natives = GameEditorNatives(DraftReads::kDummyTextTests);
    REQUIRE(natives.CanRead());

    std::array<char16_t, kDraftLimit> into{};
    const auto read = natives.Read(thread, Engine::Box(t.box), into);
    REQUIRE(read);
    CHECK_EQ(std::u16string_view(into.data(), *read), kDummy);
    CHECK_EQ(t.log, std::vector<std::string>{"init text", "get text", "init string", "to string",
                                             "destroy string", "destroy text"});
    t.CheckReleased();

    std::array<char16_t, kDummy.size()> exact{};
    CHECK_EQ(natives.Read(thread, Engine::Box(t.box), exact).value_or(0), kDummy.size());
    t.CheckReleased();
  });
}

TEST_CASE("an opted-in read of a text longer than the span copies nothing and releases both") {
  Engine t;
  Other other;
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(Engine::Resolve(thread, other.group).empty());
    ue::SetTextReadFinder(&Engine::Find);
    std::array<char16_t, 4> into{};
    const auto read =
        GameEditorNatives(DraftReads::kDummyTextTests).Read(thread, Engine::Box(t.box), into);
    REQUIRE_FALSE(read);
    CHECK_EQ(read.error().message.find("dummy"), std::string::npos);
    CHECK(std::ranges::all_of(into, [](char16_t unit) { return unit == u'\0'; }));
    t.CheckReleased();
  });
}

TEST_CASE("the mod's natives never read, even with the reader ready") {
  Engine t;
  Other other;
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(Engine::Resolve(thread, other.group).empty());
    ue::SetTextReadFinder(&Engine::Find);
    auto& natives = GameEditorNatives();
    CHECK_FALSE(natives.CanRead());
    std::array<char16_t, kDraftLimit> into{};
    CHECK_FALSE(natives.Read(thread, Engine::Box(t.box), into));
    CHECK_FALSE(SettingsEditor::Create(thread, natives, ue::Object(t.tree)));
  });
  CHECK(t.log.empty());
}

TEST_CASE("without the draft finder an opted-in read touches nothing") {
  Engine t;
  Other other;
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(Engine::Resolve(thread, other.group).empty());
    auto& natives = GameEditorNatives(DraftReads::kDummyTextTests);
    CHECK_FALSE(natives.CanRead());
    std::array<char16_t, kDraftLimit> into{};
    CHECK_FALSE(natives.Read(thread, Engine::Box(t.box), into));
  });
  CHECK(t.log.empty());
}

TEST_CASE("an unresolved text conversion disables only the editor's group") {
  Engine t(/*with_conversion=*/false);
  Other other;
  test::OnGameThread([&](ue::GameThread thread) {
    CHECK_FALSE(Engine::Resolve(thread, other.group).empty());
    CHECK(other.group.Ready());
    CHECK_FALSE(SettingsEditorDeclarations().Ready());
    ue::SetTextReadFinder(&Engine::Find);

    auto& natives = GameEditorNatives(DraftReads::kDummyTextTests);
    CHECK_FALSE(natives.CanRead());
    const auto editor = SettingsEditor::Create(thread, natives, ue::Object(t.tree));
    REQUIRE_FALSE(editor);
    CHECK_EQ(editor.error().message, "Settings editing unavailable");
    std::array<char16_t, kDraftLimit> into{};
    CHECK_FALSE(natives.Read(thread, Engine::Box(t.box), into));
  });
  CHECK(t.log.empty());
}

TEST_CASE("an opted-in read refuses a box that isn't a live editor box before any call") {
  Engine t;
  Other other;
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(Engine::Resolve(thread, other.group).empty());
    ue::SetTextReadFinder(&Engine::Find);
    auto& natives = GameEditorNatives(DraftReads::kDummyTextTests);
    std::array<char16_t, kDraftLimit> into{};

    auto moved = Engine::Box(t.box);
    ++moved.index;
    const auto stale = natives.Read(thread, moved, into);
    REQUIRE_FALSE(stale);
    CHECK_EQ(stale.error().message, "stale Settings editor box");
    const auto plain = natives.Read(thread, Engine::Box(t.plain_box), into);
    REQUIRE_FALSE(plain);
    CHECK_EQ(plain.error().message, "stale Settings editor box");
  });
  CHECK(t.log.empty());
}

}  // namespace
}  // namespace cvap::cv
