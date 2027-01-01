// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/text_read.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "support/fake_memory.h"
#include "ue/containers.h"
#include "ue/declare.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/label.h"
#include "ue/task_queue.h"
#include "ue/ue.h"

namespace cvap {
namespace {
using memory::Address;
using test::FakeEngine;

// EPropertyFlags and EFunctionFlags (UE 4.18), as the Steam SDK gives these frames
// (research/connection-ui.md, "Text entry and ownership").
constexpr uint64_t kConstParm = 0x2;
constexpr uint64_t kParm = 0x80;
constexpr uint64_t kOutParm = 0x100;
constexpr uint64_t kZeroConstructor = 0x200;
constexpr uint64_t kReturnParm = 0x400;
constexpr uint64_t kReferenceParm = 0x8000000;
constexpr uint64_t kPlainOldData = 1ULL << 30;
constexpr uint32_t kNative = 0x400;
constexpr uint32_t kNativeStatic = 0x400 | 0x2000;

constexpr std::u16string_view kDummy = u"dummy-secret";
// The box's text and the initializer's empty text, as their two pointers.
constexpr Address kBoxData = 0xB0C5, kBoxReference = 0xB0C6;
constexpr Address kEmptyData = 0xE0, kEmptyReference = 0xE1;
// The text Conv_StringToText makes, as its two pointers.
constexpr Address kMadeData = 0x7E47, kMadeReference = 0x7E48;

enum class Shape : uint8_t {
  kText,
  kEmptyNoBuffer,
  kEmptyWithNul,
  kNumOverMax,
  kNegativeNum,
  kNullDataWithNum,
  kNullDataWithMax,
  kOverlong,
  kNoTerminator,
  kInteriorNul,
  kUnreadable
};

// Runs fn with a GameThread token: on this thread, as the queue's own.
void OnGameThread(const std::function<void(ue::GameThread)>& fn) {
  ue::TaskQueue queue;
  queue.RunQueued();
  const auto ran = queue.Run(fn, std::chrono::seconds(1));
  if (!ran) MESSAGE(ran.error().message);
  REQUIRE(ran);
}

// An address no fake region holds.
constexpr Address kNowhere = 0x7000'0000'0000;

// Counts the views of `watched`'s bytes, passing every view on to `memory`.
class Watch final : public memory::Source {
 public:
  Watch(const test::FakeMemory& memory, Address watched) : memory_(memory), watched_(watched) {
    memory::SetSource(this);
  }
  Watch(const Watch&) = delete;
  Watch& operator=(const Watch&) = delete;
  Watch(Watch&&) = delete;
  Watch& operator=(Watch&&) = delete;
  ~Watch() override { memory::SetSource(&memory_); }

  [[nodiscard]] std::span<const std::byte> View(Address address, std::size_t size) const override {
    if (address >= watched_) ++views_;
    return memory_.View(address, size);
  }

  [[nodiscard]] int Views() const { return views_; }

 private:
  const test::FakeMemory& memory_;
  Address watched_;
  mutable int views_ = 0;
};

// An FString's header: Data, ArrayNum (counting the NUL), ArrayMax.
struct StringHeader {
  Address data;
  int32_t num, max;
};

struct Trial;
Trial* active = nullptr;

struct Trial {
  test::FakeMemory memory;
  FakeEngine fake{memory};
  Address text_type = fake.PropertyClass("TextProperty");
  Address str_type = fake.PropertyClass("StrProperty");
  Address box_class = fake.MakeClass("EditableTextBox", fake.ObjectClass());
  Address library_class = fake.MakeClass("KismetTextLibrary", fake.ObjectClass());
  Address library = fake.AddObject("Default__KismetTextLibrary", library_class, 0,
                                   FakeEngine::kRfClassDefaultObject);
  Address box = fake.AddObject("EditableTextBox_0", box_class);
  Address thunk = memory.Allocate(16);
  Address get_text, convert, text_return, text_input, string_return;
  Address to_text, string_input, made_return;
  Address text_table = memory.Allocate(8), string_table = memory.Allocate(8);
  Address box_vtable = memory.Allocate(std::size_t{0x40} * 8);
  Address library_vtable = memory.Allocate(std::size_t{0x40} * 8);

  ue::Declarations group{"text read"};
  struct Box : ue::Bind {
    explicit Box(ue::Declarations& g) : Bind(g, "EditableTextBox") {}
    ue::MemberFunction<ue::FText()> get_text{*this, "GetText", {}};
  } box_type{group};
  struct Library : ue::Bind {
    explicit Library(ue::Declarations& g) : Bind(g, "KismetTextLibrary") {}
    ue::StaticFunction<ue::FString(ue::FText)> to_string{*this, "Conv_TextToString", {"InText"}};
    ue::StaticFunction<ue::FText(ue::FString)> to_text{*this, "Conv_StringToText", {"inString"}};
  } library_type{group};

  // What happened, in order, and what is still alive.
  std::vector<std::string> log;
  int texts = 0, strings = 0;
  Shape shape = Shape::kText;
  bool no_string_destroy = false;
  Address buffer = 0;
  int32_t buffer_units = 0;
  Address freed = 0;
  Address destroyed_data = kBoxData;  // what a destroyed text slot must hold
  std::u16string converted;           // what Conv_StringToText was given

  explicit Trial(uint64_t input_flags = kConstParm | kParm | kOutParm | kReferenceParm,
                 uint16_t get_text_size = 24)
      : get_text(fake.AddFunction(box_class, "GetText", kNative, get_text_size, 0, thunk)),
        convert(fake.AddFunction(library_class, "Conv_TextToString", kNativeStatic, 40, 24, thunk)),
        text_return(fake.AddProperty(get_text, "ReturnValue", text_type, 0, 24,
                                     kParm | kOutParm | kReturnParm)),
        text_input(fake.AddProperty(convert, "InText", text_type, 0, 24, input_flags)),
        string_return(fake.AddProperty(convert, "ReturnValue", str_type, 24, 16,
                                       kParm | kOutParm | kZeroConstructor | kReturnParm)),
        to_text(fake.AddFunction(library_class, "Conv_StringToText", kNativeStatic, 40, 16, thunk)),
        string_input(
            fake.AddProperty(to_text, "inString", str_type, 0, 16, kParm | kZeroConstructor)),
        made_return(fake.AddProperty(to_text, "ReturnValue", text_type, 16, 24,
                                     kParm | kOutParm | kReturnParm)) {
    active = this;
    ue::SetGlobals(fake.Globals());
    // A property's first word is its class's vtable, where the finder looks its methods up.
    for (const Address text : {text_return, text_input, made_return}) {
      memory.Write(text, text_table);
    }
    for (const Address string : {string_return, string_input}) memory.Write(string, string_table);
    SetProcessEvent(box, box_vtable, &GetTextEvent);
    SetProcessEvent(library, library_vtable, &ConvertEvent);
    ue::SetTextReadFinder(&Find);

    std::vector<std::string> errors;
    OnGameThread([&](ue::GameThread thread) {
      std::array groups = {&group};
      for (const Error& error : ue::Resolve(thread, groups).errors) errors.push_back(error.message);
    });
    REQUIRE(errors.empty());
  }
  Trial(const Trial&) = delete;
  Trial& operator=(const Trial&) = delete;
  Trial(Trial&&) = delete;
  Trial& operator=(Trial&&) = delete;
  ~Trial() {
    ue::SetTextReadFinder(nullptr);
    active = nullptr;
  }

  void SetProcessEvent(Address object, Address vtable, void (*event)(Address, Address, void*)) {
    memory.Write(vtable + (Address{0x3F} * 8), event);
    memory.Write(object, vtable);
  }

  // The checked property methods: text and string initialize and destroy.
  static Address Find(Address table, std::string_view operation) {
    if (table == active->text_table) {
      if (operation == "initialize") return std::bit_cast<Address>(&TextInit);
      if (operation == "destroy") return std::bit_cast<Address>(&TextDestroy);
    }
    if (table == active->string_table) {
      if (operation == "initialize") return std::bit_cast<Address>(&StringInit);
      if (operation == "destroy" && !active->no_string_destroy) {
        return std::bit_cast<Address>(&StringDestroy);
      }
    }
    return 0;
  }

  static void TextInit(Address /*property*/, Address value) {
    active->log.emplace_back("init text");
    ++active->texts;
    // The slot is in the caller's parameter block, outside fake memory.
    const std::array empty{kEmptyData, kEmptyReference};
    std::memcpy(memory::Pointer(value), empty.data(), sizeof(empty));
  }
  static void TextDestroy(Address /*property*/, Address value) {
    active->log.emplace_back("destroy text");
    --active->texts;
    Address data = 0;
    std::memcpy(&data, memory::Pointer(value), sizeof(data));
    CHECK_EQ(data, active->destroyed_data);
  }
  static void StringInit(Address /*property*/, Address value) {
    active->log.emplace_back("init string");
    ++active->strings;
    std::memset(memory::Pointer(value), 0, 16);
  }
  static void StringDestroy(Address /*property*/, Address value) {
    active->log.emplace_back("destroy string");
    --active->strings;
    Address data = 0;
    std::memcpy(&data, memory::Pointer(value), sizeof(data));
    if (data != 0) active->freed = data;
  }

  // execGetText: swaps its result into the caller's initialized slot.
  static void GetTextEvent(Address object, Address /*function*/, void* params) {
    active->log.emplace_back("get text");
    CHECK_EQ(object, active->box);
    CHECK_EQ(active->texts, 1);
    const std::span slot(static_cast<std::byte*>(params), 2 * sizeof(Address));
    Address data = 0;
    std::memcpy(&data, slot.data(), sizeof(data));
    CHECK_EQ(data, kEmptyData);
    const std::array text{kBoxData, kBoxReference};
    std::memcpy(slot.data(), text.data(), sizeof(text));
  }

  // execConv_StringToText: copies the borrowed string, swaps a fresh text into the initialized
  // slot.
  static void FromStringEvent(void* params) {
    active->log.emplace_back("to text");
    CHECK_EQ(active->texts, 1);
    const std::span bytes(static_cast<std::byte*>(params), 40);
    StringHeader input{};
    std::memcpy(&input, bytes.data(), sizeof(input));
    REQUIRE_GT(input.num, 0);
    CHECK_EQ(input.max, input.num);
    // The string is the mod's own buffer, outside fake memory.
    const std::span units(memory::Pointer<const char16_t>(input.data),
                          static_cast<std::size_t>(input.num));
    CHECK_EQ(units.back(), u'\0');
    active->converted.assign(units.begin(), units.end() - 1);
    const auto slot = bytes.subspan(16, 2 * sizeof(Address));
    Address data = 0;
    std::memcpy(&data, slot.data(), sizeof(data));
    CHECK_EQ(data, kEmptyData);
    const std::array text{kMadeData, kMadeReference};
    std::memcpy(slot.data(), text.data(), sizeof(text));
  }

  // execConv_TextToString: reads the borrowed text, moves a fresh string into a zeroed slot.
  static void ConvertEvent(Address /*object*/, Address function, void* params) {
    if (function == active->to_text) {
      FromStringEvent(params);
      return;
    }
    active->log.emplace_back("to string");
    const std::span bytes(static_cast<std::byte*>(params), 40);
    Address input = 0;
    std::memcpy(&input, bytes.data(), sizeof(input));
    CHECK_EQ(input, kBoxData);
    CHECK_EQ(active->strings, 1);
    const auto result = bytes.subspan(24, sizeof(StringHeader));
    StringHeader header{};
    std::memcpy(&header, result.data(), sizeof(header));
    CHECK_EQ(header.data, 0);
    header = active->MakeString();
    std::memcpy(result.data(), &header, sizeof(header));
  }

  [[nodiscard]] StringHeader MakeString() {
    std::u16string units(kDummy);
    units.push_back(u'\0');
    auto num = static_cast<int32_t>(units.size());
    switch (shape) {
      case Shape::kEmptyNoBuffer:
        return StringHeader{.data = 0, .num = 0, .max = 0};
      case Shape::kEmptyWithNul:
        units = std::u16string(1, u'\0');
        num = 1;
        break;
      case Shape::kNoTerminator:
        units.back() = u'x';
        break;
      case Shape::kInteriorNul:
        units[3] = u'\0';
        break;
      default:
        break;
    }
    units.append(4, u'x');  // slack up to Max
    buffer_units = static_cast<int32_t>(units.size());
    buffer = memory.Allocate(units.size() * 2);
    memory.WriteBytes(buffer, std::as_bytes(std::span(units)));
    StringHeader header{.data = buffer, .num = num, .max = buffer_units};
    if (shape == Shape::kNumOverMax) header.max = header.num - 1;  // otherwise well formed
    if (shape == Shape::kNegativeNum) header.num = -1;
    if (shape == Shape::kNullDataWithNum) header.data = 0;
    if (shape == Shape::kNullDataWithMax) header = {.data = 0, .num = 0, .max = buffer_units};
    // A claimed length far past any reader's buffer, at an address no region holds.
    if (shape == Shape::kOverlong) header = {.data = kNowhere, .num = 1 << 29, .max = 1 << 29};
    if (shape == Shape::kUnreadable) header.max = 4096;
    return header;
  }

  // GetText, then Conv_TextToString into `into`.
  [[nodiscard]] Result<std::size_t> Read(std::span<char16_t> into) {
    active = this;  // the fake's methods and events record into this trial
    Result<std::size_t> read = Fail("not read");
    OnGameThread([&](ue::GameThread thread) {
      const ue::TextGetter getter(box_type.get_text);
      const ue::TextToString convert_text(library_type.to_string);
      const auto with = ue::WithText(thread, getter, ue::Object(box), [&](const ue::FText& text) {
        read = ue::CopyText(thread, convert_text, text, into);
        return read ? Result<void>{} : std::unexpected(read.error());
      });
      if (!with) read = std::unexpected(with.error());
    });
    return read;
  }

  // Conv_StringToText of `text`, lent to `use` (which logs "use").
  [[nodiscard]] Result<void> MakeText(std::u16string_view text,
                                      const std::function<Result<void>(const ue::FText&)>& use) {
    active = this;
    destroyed_data = kMadeData;
    Result<void> made = Fail("not made");
    OnGameThread([&](ue::GameThread thread) {
      made = ue::WithStringText(thread, ue::LabelConversion(library_type.to_text), text,
                                [&](const ue::FText& made_text) {
                                  log.emplace_back("use");
                                  CHECK_EQ(texts, 1);
                                  Address data = 0;
                                  std::memcpy(&data, made_text.Bytes().data(), sizeof(data));
                                  CHECK_EQ(data, kMadeData);
                                  return use(made_text);
                                });
    });
    return made;
  }

  void CheckReleased() const {
    CHECK_EQ(texts, 0);
    CHECK_EQ(strings, 0);
    CHECK_LE(std::ranges::count(log, "init text"), 1);
    CHECK_LE(std::ranges::count(log, "init string"), 1);
  }
};

void CheckNoText(const Result<std::size_t>& read) {
  REQUIRE_FALSE(read);
  CHECK_EQ(read.error().message.find("dummy"), std::string::npos);
}

TEST_CASE("a text read copies the whole text and releases the string and the text once") {
  Trial t;
  std::array<char16_t, 32> into{};
  const auto read = t.Read(into);
  REQUIRE(read);
  CHECK_EQ(std::u16string_view(into.data(), *read), kDummy);
  CHECK_EQ(t.freed, t.buffer);
  CHECK_EQ(t.log, std::vector<std::string>{"init text", "get text", "init string", "to string",
                                           "destroy string", "destroy text"});
  t.CheckReleased();
}

TEST_CASE("a text read into a short buffer copies nothing and still releases both") {
  Trial t;
  std::array<char16_t, 4> into{};
  CheckNoText(t.Read(into));
  CHECK(std::ranges::all_of(into, [](char16_t unit) { return unit == u'\0'; }));
  CHECK_EQ(t.freed, t.buffer);
  t.CheckReleased();

  Trial exact;
  std::array<char16_t, kDummy.size()> fits{};
  CHECK_EQ(exact.Read(fits).value_or(0), kDummy.size());
  exact.CheckReleased();
}

TEST_CASE("a claimed length past the buffer is refused from the header alone") {
  Trial t;
  t.shape = Shape::kOverlong;
  std::array<char16_t, 32> into{};
  const Watch watch(t.memory, kNowhere);
  const auto read = t.Read(into);
  REQUIRE_FALSE(read);
  CHECK_EQ(read.error().message, "text too long");
  CHECK_EQ(watch.Views(), 0);
  CHECK(std::ranges::all_of(into, [](char16_t unit) { return unit == u'\0'; }));
  t.CheckReleased();
}

TEST_CASE("an empty text reads as zero, with or without a buffer") {
  for (const Shape shape : {Shape::kEmptyNoBuffer, Shape::kEmptyWithNul}) {
    Trial t;
    t.shape = shape;
    std::array<char16_t, 4> into{};
    CHECK_EQ(t.Read(into).value_or(99), 0);
    CHECK_EQ(t.freed, t.buffer);
    t.CheckReleased();
  }
}

TEST_CASE("a string whose NULs are wrong is refused and released") {
  for (const Shape shape : {Shape::kNoTerminator, Shape::kInteriorNul}) {
    Trial t;
    t.shape = shape;
    std::array<char16_t, 32> into{};
    CheckNoText(t.Read(into));
    CHECK(std::ranges::all_of(into, [](char16_t unit) { return unit == u'\0'; }));
    CHECK_EQ(t.freed, t.buffer);
    t.CheckReleased();
  }
}

TEST_CASE("a string header that doesn't bound its buffer is refused and released") {
  for (const Shape shape : {Shape::kNumOverMax, Shape::kNegativeNum, Shape::kNullDataWithNum,
                            Shape::kNullDataWithMax, Shape::kUnreadable}) {
    Trial t;
    t.shape = shape;
    std::array<char16_t, 32> into{};
    CheckNoText(t.Read(into));
    CHECK(std::ranges::all_of(into, [](char16_t unit) { return unit == u'\0'; }));
    t.CheckReleased();
  }
}

TEST_CASE("a frame unlike the Steam SDK's is refused before anything is initialized") {
  Trial wrong_get(kConstParm | kParm | kOutParm | kReferenceParm, 32);
  std::array<char16_t, 32> into{};
  CheckNoText(wrong_get.Read(into));
  CHECK(wrong_get.log.empty());

  Trial copied_input(kConstParm | kParm | kOutParm);
  CheckNoText(copied_input.Read(into));
  CHECK_EQ(copied_input.log, std::vector<std::string>{"init text", "get text", "destroy text"});
  copied_input.CheckReleased();

  Trial trivial_return;
  trivial_return.memory.Write(trivial_return.string_return + FakeEngine::kPropertyFlags,
                              kParm | kOutParm | kReturnParm | kPlainOldData);
  CheckNoText(trivial_return.Read(into));
  CHECK_EQ(std::ranges::count(trivial_return.log, "init string"), 0);
  trivial_return.CheckReleased();

  Trial foreign;
  foreign.memory.Write(foreign.convert + FakeEngine::kObjectOuter, foreign.box_class);
  CheckNoText(foreign.Read(into));
  CHECK_EQ(std::ranges::count(foreign.log, "init string"), 0);
  foreign.CheckReleased();
}

TEST_CASE("an unchecked string method stops the read and releases the text") {
  Trial t;
  t.no_string_destroy = true;
  std::array<char16_t, 32> into{};
  CheckNoText(t.Read(into));
  CHECK_EQ(t.log, std::vector<std::string>{"init text", "get text", "destroy text"});
  t.CheckReleased();

  Trial unset;
  ue::SetTextReadFinder(nullptr);
  CheckNoText(unset.Read(into));
  CHECK(unset.log.empty());
}

TEST_CASE("a text read refuses an object that isn't a live box") {
  Trial t;
  OnGameThread([&](ue::GameThread thread) {
    const ue::TextGetter getter(t.box_type.get_text);
    const auto with = ue::WithText(thread, getter, ue::Object(t.library),
                                   [](const ue::FText&) { return Result<void>{}; });
    CHECK_FALSE(with);
  });
  CHECK(t.log.empty());
}

TEST_CASE("a string converts into an owned text that is lent once and then released") {
  for (const std::u16string_view text : {kDummy, std::u16string_view()}) {
    Trial t;
    const auto made = t.MakeText(text, [](const ue::FText&) { return Result<void>{}; });
    CHECK(made);
    CHECK_EQ(t.converted, text);
    CHECK_EQ(t.log, std::vector<std::string>{"init text", "to text", "use", "destroy text"});
    t.CheckReleased();
  }
}

TEST_CASE("a string with an interior NUL is refused before conversion") {
  Trial trial;
  constexpr std::u16string_view kText(u"a\0b", 3);
  const auto made = trial.MakeText(kText, [](const ue::FText&) { return Result<void>{}; });
  CHECK_FALSE(made);
  CHECK(trial.log.empty());
  trial.CheckReleased();
}

TEST_CASE("a failed use of a converted text still releases it once") {
  Trial t;
  const auto made = t.MakeText(kDummy, [](const ue::FText&) { return Fail("use failed"); });
  REQUIRE_FALSE(made);
  CHECK_EQ(made.error().message, "use failed");
  CHECK_EQ(t.log, std::vector<std::string>{"init text", "to text", "use", "destroy text"});
  t.CheckReleased();
}

TEST_CASE("a string conversion unlike the Steam SDK's is refused before anything is initialized") {
  const auto unused = [](const ue::FText&) { return Result<void>{}; };

  Trial trivial_return;
  trivial_return.memory.Write(trivial_return.made_return + FakeEngine::kPropertyFlags,
                              kParm | kOutParm | kReturnParm | kPlainOldData);
  CHECK_FALSE(trivial_return.MakeText(kDummy, unused));
  CHECK(trivial_return.log.empty());

  Trial output_string;
  output_string.memory.Write(output_string.string_input + FakeEngine::kPropertyFlags,
                             kParm | kOutParm);
  CHECK_FALSE(output_string.MakeText(kDummy, unused));
  CHECK(output_string.log.empty());

  Trial foreign;
  foreign.memory.Write(foreign.to_text + FakeEngine::kObjectOuter, foreign.box_class);
  CHECK_FALSE(foreign.MakeText(kDummy, unused));
  CHECK(foreign.log.empty());

  Trial unset;
  ue::SetTextReadFinder(nullptr);
  CHECK_FALSE(unset.MakeText(kDummy, unused));
  CHECK(unset.log.empty());
}

TEST_CASE("a wiped text holds only NULs") {
  std::array<char16_t, 4> units{u'a', u'b', u'c', u'd'};
  ue::WipeText(units);
  CHECK(std::ranges::all_of(units, [](char16_t unit) { return unit == u'\0'; }));
}

}  // namespace
}  // namespace cvap
