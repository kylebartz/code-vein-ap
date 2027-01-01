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
#include <functional>
#include <initializer_list>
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
#include "cv/ui.h"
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
constexpr int32_t kSlot = 0x90;

constexpr std::u16string_view kDummy = u"dummy-secret";
// The box's text and the initializer's empty text, as their two pointers.
constexpr Address kBoxData = 0xB0C5, kBoxReference = 0xB0C6;
constexpr Address kEmptyData = 0xE0, kEmptyReference = 0xE1;
// Conv_StringToText's texts: their first pointer is kMadeData plus the index of their string.
constexpr Address kMadeData = 0x7E00, kMadeReference = 0x7EFF;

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
  Address set_read_only = 0, get_text = 0, convert = 0, set_text = 0, to_text = 0;
  Address box = 0, plain_box = 0, tree = 0;
  Address instance = 0, trial_box = 0;  // the dummy read's outer and box
  Address buffer = 0;

  std::vector<std::string> log;
  int texts = 0, strings = 0;

  // The box's text (kBoxData: the dummy); what Conv_StringToText was given, in order.
  Address box_text = kBoxData;
  std::vector<std::u16string> made;
  // Fault injection: run after each SetText; make a string of another text; ignore SetText from
  // this call on (counted from 1); make the next string conversion's header malformed.
  std::function<void(int)> after_set;
  std::function<void()> during_convert;  // inside Conv_StringToText
  bool other_text = false;
  int ignore_set_from = 0;
  bool malformed_once = false;
  int sets = 0;

  // Without `with_conversion`, KismetTextLibrary has no Conv_TextToString.
  // Without `with_set_text`, EditableTextBox has no SetText.
  explicit Engine(bool with_conversion = true, bool with_set_text = true, bool with_slot = true) {
    active = this;
    ue::SetGlobals(fake.Globals());
    memory.Write(vtable + (Address{0x3F} * 8), &ProcessEvent);
    AddBox(with_set_text, with_slot);
    AddLibrary(with_conversion);
    AddStrings();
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

  Address Object(std::string_view name, Address cls, int32_t flags = 0, Address outer = 0) {
    const Address object = fake.AddObject(name, cls, outer, flags);
    memory.Write(object, vtable);
    return object;
  }

  Address Bool(Address owner, std::string_view name, int32_t offset, uint64_t flags = 0) {
    const Address property = fake.AddProperty(owner, name, bools, offset, 1, flags);
    memory.Write<uint8_t>(property + FakeEngine::kBoolFieldMask, 0xFF);
    return property;
  }

  void AddBox(bool with_set_text, bool with_slot) {
    const Address widget_class = fake.MakeClass("Widget", fake.ObjectClass(), 0x100);
    if (with_slot) {
      fake.AddProperty(widget_class, "Slot", fake.PropertyClass("ObjectProperty"), kSlot, 8);
    }
    box_class = fake.MakeClass("EditableTextBox", widget_class, 0x100);
    Bool(box_class, "IsPassword", kIsPassword);
    Bool(box_class, "IsReadOnly", kIsReadOnly);
    if (with_set_text) {
      set_text = fake.AddFunction(box_class, "SetText", kNative, 24, 0xFFFF, thunk);
      memory.Write(fake.AddProperty(set_text, "InText", text_type, 0, 24, kParm), text_table);
    }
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
    instance = Object("GameInstance_0", fake.ObjectClass());
    trial_box = Object("AppEditableTextBox_1", app_class, 0, instance);
    memory.Write<uint8_t>(trial_box + kIsPassword, 1);
    memory.Write<uint8_t>(trial_box + kIsReadOnly, 1);
  }

  void AddLibrary(bool with_conversion) {
    library_class = fake.MakeClass("KismetTextLibrary", fake.ObjectClass());
    Object("Default__KismetTextLibrary", library_class, FakeEngine::kRfClassDefaultObject);
    to_text = fake.AddFunction(library_class, "Conv_StringToText", kNativeStatic, 40, 16, thunk);
    memory.Write(fake.AddProperty(to_text, "inString", str_type, 0, 16, kParm | kZeroConstructor),
                 string_table);
    memory.Write(
        fake.AddProperty(to_text, "ReturnValue", text_type, 16, 24, kParm | kOutParm | kReturnParm),
        text_table);
    if (!with_conversion) return;
    convert = fake.AddFunction(library_class, "Conv_TextToString", kNativeStatic, 40, 24, thunk);
    memory.Write(fake.AddProperty(convert, "InText", text_type, 0, 24,
                                  kConstParm | kParm | kOutParm | kReferenceParm),
                 text_table);
    memory.Write(fake.AddProperty(convert, "ReturnValue", str_type, 24, 16,
                                  kParm | kOutParm | kZeroConstructor | kReturnParm),
                 string_table);
  }

  // The names group's other library (cv/names.cc).
  void AddStrings() {
    const Address strings_class = fake.MakeClass("KismetStringLibrary", fake.ObjectClass());
    Object("Default__KismetStringLibrary", strings_class, FakeEngine::kRfClassDefaultObject);
    const Address to_name =
        fake.AddFunction(strings_class, "Conv_StringToName", kNativeStatic, 24, 16, thunk);
    fake.AddProperty(to_name, "inString", str_type, 0, 16, kParm | kZeroConstructor);
    fake.AddProperty(to_name, "ReturnValue", fake.PropertyClass("NameProperty"), 16, 8,
                     kParm | kOutParm | kReturnParm);
  }

  // Resolve the editor, the trial, their shared widget slot, names and an independent group.
  static std::vector<std::string> Resolve(ue::GameThread thread, ue::Declarations& other) {
    std::array groups = {&SettingsEditorDeclarations(), &SettingsDummyTrialDeclarations(),
                         &Ui().slot_group, &NameDeclarations(), &other};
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

  // The box that returns `trial_box`, as the mod's maker would after Create.
  static Result<EditorBox> MakeBox(ue::GameThread /*thread*/, ue::Object outer) {
    active->log.emplace_back("make box");
    CHECK_EQ(outer.Address(), active->instance);
    return Box(active->trial_box);
  }

  // A fresh engine string holding `text`, as a header: Data, Num, Max.
  [[nodiscard]] std::array<Address, 2> String(std::u16string_view text) {
    if (text.empty()) return {0, 0};
    std::u16string units(text);
    units.push_back(u'\0');
    const Address data = memory.Allocate(units.size() * 2);
    memory.WriteBytes(data, std::as_bytes(std::span(units)));
    auto num = static_cast<uint64_t>(units.size());
    if (malformed_once) {
      malformed_once = false;
      num += 1;  // Num past Max
      return {data, num | ((num - 1) << 32)};
    }
    return {data, num | (num << 32)};
  }

  // SetIsReadOnly stores its argument; SetText keeps the text's first pointer; GetText swaps the
  // box's text into the initialized slot; Conv_StringToText records its string and swaps a made
  // text in; Conv_TextToString moves the text's string into its zeroed slot.
  static void ProcessEvent(Address object, Address function, void* params) {
    auto* frame = static_cast<std::byte*>(params);
    if (function == active->set_read_only) {
      active->log.emplace_back("set read-only");
      active->memory.Write<uint8_t>(object + kIsReadOnly, static_cast<uint8_t>(*frame));
      return;
    }
    if (function == active->set_text) {
      active->log.emplace_back("set text");
      CHECK_EQ(object, active->trial_box);
      const int count = ++active->sets;
      if (active->ignore_set_from == 0 || count < active->ignore_set_from) {
        std::memcpy(&active->box_text, frame, sizeof(Address));
      }
      if (active->after_set) active->after_set(count);
      return;
    }
    if (function == active->get_text) {
      active->log.emplace_back("get text");
      const std::array text{active->box_text, kBoxReference};
      std::memcpy(frame, text.data(), sizeof(text));
      return;
    }
    if (function == active->to_text) {
      active->log.emplace_back("to text");
      const std::span bytes(frame, 40);
      std::array<Address, 2> input{};
      std::memcpy(input.data(), bytes.data(), sizeof(input));
      const auto num = static_cast<std::size_t>(input[1] & 0xFFFF'FFFF);
      // The string is the mod's own buffer, outside fake memory.
      std::u16string text(memory::Pointer<const char16_t>(input[0]), num - 1);
      if (active->other_text && !text.empty()) text = u"other-dummy";
      const std::array made{kMadeData + active->made.size(), kMadeReference};
      active->made.push_back(text);
      if (active->during_convert) active->during_convert();
      std::memcpy(bytes.subspan(16).data(), made.data(), sizeof(made));
      return;
    }
    REQUIRE_EQ(function, active->convert);
    active->log.emplace_back("to string");
    const std::span bytes(frame, 40);
    Address text = 0;
    std::memcpy(&text, bytes.data(), sizeof(text));
    std::array<Address, 2> header{};
    if (text == kBoxData) {
      const auto units = static_cast<uint64_t>(kDummy.size() + 1);
      header = {active->buffer, units | (units << 32)};
    } else {
      header = active->String(active->made.at(text - kMadeData));
    }
    std::memcpy(bytes.subspan(24).data(), header.data(), sizeof(header));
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

// The dummy read on the trial's box, with the reader ready and every group resolved.
DummyRead RunTrial(Engine& t, Other& other) {
  DummyRead result = DummyRead::kMatched;
  test::OnGameThread([&](ue::GameThread thread) {
    REQUIRE(Engine::Resolve(thread, other.group).empty());
    ue::SetTextReadFinder(&Engine::Find);
    result = RunDummyRead(thread, ue::Object(t.instance), &Engine::MakeBox);
  });
  return result;
}

const std::vector<std::string> kWrite = {"init text", "to text", "set text", "destroy text"};
const std::vector<std::string> kRead = {"init text", "get text",       "init string",
                                        "to string", "destroy string", "destroy text"};

std::vector<std::string> Steps(std::initializer_list<std::vector<std::string>> parts) {
  std::vector<std::string> steps{"make box"};
  for (const auto& part : parts) steps.insert(steps.end(), part.begin(), part.end());
  return steps;
}

TEST_CASE("the dummy read writes, reads back, blanks and checks the box, releasing each text") {
  Engine t;
  Other other;
  CHECK_EQ(RunTrial(t, other), DummyRead::kMatched);
  CHECK_EQ(t.log, Steps({kWrite, kRead, kWrite, kRead}));
  REQUIRE_EQ(t.made.size(), 2);
  CHECK_FALSE(t.made[0].empty());
  CHECK(t.made[1].empty());
  CHECK_EQ(t.box_text, kMadeData + 1);  // left blank
  t.CheckReleased();
}

TEST_CASE("a dummy read of another text reports a mismatch and still blanks the box") {
  Engine t;
  Other other;
  t.other_text = true;
  CHECK_EQ(RunTrial(t, other), DummyRead::kMismatched);
  CHECK_EQ(t.log, Steps({kWrite, kRead, kWrite, kRead}));
  t.CheckReleased();
}

TEST_CASE("a failed read after the write still blanks and checks the box") {
  Engine t;
  Other other;
  t.malformed_once = true;
  CHECK_EQ(RunTrial(t, other), DummyRead::kFailed);
  CHECK_EQ(t.log, Steps({kWrite, kRead, kWrite, kRead}));
  CHECK_EQ(t.box_text, kMadeData + 1);
  t.CheckReleased();
}

TEST_CASE("a box that doesn't read back empty after blanking fails its cleanup") {
  Engine t;
  Other other;
  t.ignore_set_from = 2;
  CHECK_EQ(RunTrial(t, other), DummyRead::kCleanupFailed);
  CHECK_EQ(t.log, Steps({kWrite, kRead, kWrite, kRead}));
  t.CheckReleased();
}

TEST_CASE("a box that loses its mask or goes stale after the write is neither read nor blanked") {
  for (const auto& fault : std::vector<std::function<void(Engine&)>>{
           [](Engine& e) { e.memory.Write<uint8_t>(e.trial_box + kIsPassword, 0); },
           [](Engine& e) { e.memory.Write<uint8_t>(e.trial_box + kIsReadOnly, 0); },
           [](Engine& e) { e.memory.Write(e.trial_box + FakeEngine::kObjectClass, e.box_class); },
           [](Engine& e) { e.memory.Write(e.trial_box + kSlot, e.tree); }}) {
    Engine t;
    Other other;
    t.after_set = [&](int /*set*/) { fault(t); };
    CHECK_EQ(RunTrial(t, other), DummyRead::kCleanupFailed);
    CHECK_EQ(t.log, Steps({kWrite}));
    t.CheckReleased();
  }
}

TEST_CASE("a box that loses its mask while its text is made is never written") {
  Engine t;
  Other other;
  t.during_convert = [&] { t.memory.Write<uint8_t>(t.trial_box + kIsPassword, 0); };
  CHECK_EQ(RunTrial(t, other), DummyRead::kFailed);
  CHECK_EQ(t.log, (std::vector<std::string>{"make box", "init text", "to text", "destroy text"}));
  t.CheckReleased();
}

TEST_CASE("a box that isn't the trial's own, masked and read-only is never written") {
  for (const auto& fault : std::vector<std::function<void(Engine&)>>{
           [](Engine& e) { e.memory.Write<uint8_t>(e.trial_box + kIsPassword, 0); },
           [](Engine& e) { e.memory.Write<uint8_t>(e.trial_box + kIsReadOnly, 0); },
           [](Engine& e) { e.memory.Write(e.trial_box + FakeEngine::kObjectOuter, e.tree); },
           [](Engine& e) {
             e.memory.Write(e.trial_box + FakeEngine::kObjectClass, e.box_class);
           }}) {
    Engine t;
    Other other;
    fault(t);
    CHECK_EQ(RunTrial(t, other), DummyRead::kFailed);
    CHECK_EQ(t.log, std::vector<std::string>{"make box"});
  }
}

TEST_CASE("a box in a panel is never written, and its detach is reported unfinished") {
  // The fake resolves no panel declarations, so the editor's Detach can't run.
  Engine t;
  Other other;
  t.memory.Write(t.trial_box + kSlot, t.tree);
  CHECK_EQ(RunTrial(t, other), DummyRead::kCleanupFailed);
  CHECK_EQ(t.log, std::vector<std::string>{"make box"});
}

TEST_CASE("the dummy read makes nothing unless reading, its groups and the outer are ready") {
  SUBCASE("no draft finder") {
    Engine t;
    Other other;
    test::OnGameThread([&](ue::GameThread thread) {
      REQUIRE(Engine::Resolve(thread, other.group).empty());
      CHECK_EQ(RunDummyRead(thread, ue::Object(t.instance), &Engine::MakeBox),
               DummyRead::kUnavailable);
    });
    CHECK(t.log.empty());
  }
  SUBCASE("no SetText: only the trial's group is unresolved") {
    Engine t(/*with_conversion=*/true, /*with_set_text=*/false);
    Other other;
    test::OnGameThread([&](ue::GameThread thread) {
      CHECK_FALSE(Engine::Resolve(thread, other.group).empty());
      CHECK(Ui().slot_group.Ready());
      CHECK_FALSE(SettingsDummyTrialDeclarations().Ready());
      CHECK(SettingsEditorDeclarations().Ready());
      CHECK(NameDeclarations().Ready());
      CHECK(other.group.Ready());
      ue::SetTextReadFinder(&Engine::Find);
      CHECK(GameEditorNatives(DraftReads::kDummyTextTests).CanRead());
      CHECK_EQ(RunDummyRead(thread, ue::Object(t.instance), &Engine::MakeBox),
               DummyRead::kUnavailable);
    });
    CHECK(t.log.empty());
  }
  SUBCASE("no Widget.Slot: refuse before making the box even when SetText resolves") {
    Engine t(/*with_conversion=*/true, /*with_set_text=*/true, /*with_slot=*/false);
    Other other;
    test::OnGameThread([&](ue::GameThread thread) {
      CHECK_FALSE(Engine::Resolve(thread, other.group).empty());
      CHECK_FALSE(Ui().slot_group.Ready());
      CHECK(SettingsDummyTrialDeclarations().Ready());
      CHECK(SettingsEditorDeclarations().Ready());
      CHECK(NameDeclarations().Ready());
      ue::SetTextReadFinder(&Engine::Find);
      CHECK_EQ(RunDummyRead(thread, ue::Object(t.instance), &Engine::MakeBox),
               DummyRead::kUnavailable);
    });
    CHECK(t.log.empty());
  }
  SUBCASE("no live outer") {
    Engine t;
    Other other;
    test::OnGameThread([&](ue::GameThread thread) {
      REQUIRE(Engine::Resolve(thread, other.group).empty());
      ue::SetTextReadFinder(&Engine::Find);
      CHECK_EQ(RunDummyRead(thread, ue::Object(), &Engine::MakeBox), DummyRead::kUnavailable);
      CHECK_EQ(RunDummyRead(thread, ue::Object(t.instance + 8), &Engine::MakeBox),
               DummyRead::kUnavailable);
    });
    CHECK(t.log.empty());
  }
}

TEST_CASE("the dummy read's results are fixed lines without text") {
  std::vector<std::string_view> lines;
  for (const DummyRead result :
       {DummyRead::kMatched, DummyRead::kMismatched, DummyRead::kUnavailable, DummyRead::kFailed,
        DummyRead::kCleanupFailed}) {
    const std::string_view line = DummyReadText(result);
    CHECK_FALSE(line.empty());
    CHECK_EQ(line.find("dummy-"), std::string_view::npos);
    CHECK_EQ(std::ranges::count(lines, line), 0);
    lines.push_back(line);
  }
}

}  // namespace
}  // namespace cvap::cv
