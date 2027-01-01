// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/text_read.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "base/memory.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/label.h"
#include "ue/ue.h"

namespace cvap::ue {
namespace {
using memory::Address;

// Steam 1.53.93354 property lifetimes: RCX the property, RDX the value; ArrayDim and ElementSize
// bound the loop (research/connection-ui.md, "Text entry and ownership").
using Lifetime = void (*)(Address property, Address value);
TextReadFinder find_method = nullptr;

// EPropertyFlags (UE 4.18).
constexpr uint64_t kParm = 0x80;
constexpr uint64_t kOutParm = 0x100;
constexpr uint64_t kReturnParm = 0x400;
constexpr uint64_t kReferenceParm = 0x8000000;
constexpr uint64_t kDirections = kParm | kOutParm | kReturnParm;
constexpr uint64_t kTrivial = (1ULL << 30) | (1ULL << 36);  // IsPlainOldData, NoDestructor

struct Lifetimes {
  Lifetime initialize;
  Lifetime destroy;
};

[[nodiscard]] Result<Lifetimes> LifetimesOf(Property property) {
  const auto table = memory::Read<Address>(property.Address());
  if (find_method == nullptr || table == 0) return Fail("unsupported text read");
  const Lifetimes methods{
      .initialize = memory::Function<Lifetime>(find_method(table, "initialize")),
      .destroy = memory::Function<Lifetime>(find_method(table, "destroy"))};
  if (methods.initialize == nullptr || methods.destroy == nullptr) {
    return Fail("unsupported text read");
  }
  return methods;
}

// An owned return slot: initialized on construction, destroyed once on destruction.
class Owned {
 public:
  Owned(Lifetimes methods, Address property, Address value)
      : destroy_(methods.destroy), property_(property), value_(value) {
    methods.initialize(property_, value_);
  }
  Owned(const Owned&) = delete;
  Owned& operator=(const Owned&) = delete;
  Owned(Owned&&) = delete;
  Owned& operator=(Owned&&) = delete;
  ~Owned() { destroy_(property_, value_); }

 private:
  Lifetime destroy_;
  Address property_;
  Address value_;
};

// One parameter as the Steam SDK declares it.
struct Expected {
  int offset;
  int size;
  std::string_view type;
  uint64_t directions;
  bool owned;  // an owned, nontrivial return
};

// The frame of `fn`: native, of `owner`, with exactly these parameters. Returns them.
[[nodiscard]] Result<std::vector<PropertyInfo>> CheckFrame(Function fn, const Bind& owner,
                                                           int parms_size, int return_offset,
                                                           std::span<const Expected> expected) {
  const auto info = ReadFunctionInfo(fn);
  auto params = Properties(fn);
  bool ok = fn && info.native != 0 && Outer(fn) == owner.Type() && info.parms_size == parms_size &&
            info.return_offset == return_offset && params.size() == expected.size();
  for (std::size_t i = 0; ok && i < params.size(); ++i) {
    const auto& p = params[i];
    const auto& e = expected[i];
    ok = p.offset == e.offset && p.size == e.size && p.array_dim == 1 && p.type == e.type &&
         Outer(p.field) == fn && (p.flags & kDirections) == e.directions &&
         (!e.owned || (p.flags & kTrivial) == 0);
  }
  if (!ok) return Fail("unsupported text read layout");
  return params;
}

// FString's header (ue/containers.h layout).
struct StringHeader {
  Address data;
  int32_t num;
  int32_t max;
};
static_assert(sizeof(StringHeader) == 16);

// The length the header claims, from its scalars alone: Num (counting the NUL) within Max, Data
// present exactly when Max isn't zero, and the text no longer than `capacity` units. Nothing is
// read from the buffer.
[[nodiscard]] Result<std::size_t> ClaimedLength(const StringHeader& header, std::size_t capacity) {
  if (header.num < 0 || header.max < header.num || (header.data == 0) != (header.max == 0) ||
      header.max > std::numeric_limits<int32_t>::max() / 2) {
    return Fail("malformed text");
  }
  const auto num = static_cast<std::size_t>(header.num);
  if (num > 0 && num - 1 > capacity) return Fail("text too long");
  return num == 0 ? 0 : num - 1;
}

// Whether the header's buffer is all readable and the last of its Num units is its only NUL.
[[nodiscard]] Result<void> CheckedBuffer(const StringHeader& header) {
  if (header.data == 0) return {};
  const std::size_t bytes = sizeof(char16_t) * static_cast<std::size_t>(header.max);
  if (memory::CheckedView(header.data, bytes).size() != bytes) return Fail("malformed text");
  const auto num = static_cast<std::size_t>(header.num);
  if (num == 0) return {};
  const auto units = memory::CheckedView(header.data, sizeof(char16_t) * num);
  if (units.size() != sizeof(char16_t) * num) return Fail("malformed text");
  for (std::size_t i = 0; i < num; ++i) {
    char16_t unit = 0;
    std::memcpy(&unit, units.subspan(sizeof(char16_t) * i).data(), sizeof(unit));
    if ((unit == u'\0') != (i == num - 1)) return Fail("malformed text");
  }
  return {};
}

// Wipes a local string's units on every path (WipeText).
class Wiped {
 public:
  explicit Wiped(std::u16string& units) : units_(units) {}
  Wiped(const Wiped&) = delete;
  Wiped& operator=(const Wiped&) = delete;
  Wiped(Wiped&&) = delete;
  Wiped& operator=(Wiped&&) = delete;
  ~Wiped() { WipeText(units_); }

 private:
  std::u16string& units_;
};

}  // namespace

void SetTextReadFinder(TextReadFinder finder) { find_method = finder; }

bool HasTextReadFinder() { return find_method != nullptr; }

Result<void> WithText(GameThread thread, const TextGetter& getter, Object object,
                      const std::function<Result<void>(const FText&)>& use) {
  thread.Check();
  if (const auto ready = getter.owner->Group().Ready(); !ready) return ready;
  if (!LiveObject(thread, object.Address()) || IsTemplate(object) || !getter.owner->Is(object)) {
    return Fail("invalid text owner");
  }
  constexpr std::array kGetText = {Expected{.offset = 0,
                                            .size = FText::kSize,
                                            .type = "TextProperty",
                                            .directions = kDirections,
                                            .owned = true}};
  const auto frame = CheckFrame(getter.function, *getter.owner, FText::kSize, 0, kGetText);
  if (!frame) return std::unexpected(frame.error());
  const auto methods = LifetimesOf(frame->front().field);
  if (!methods) return std::unexpected(methods.error());

  Params params(getter.function);
  const auto slot = memory::AddressOf(params.Bytes().data());
  const Owned text(*methods, frame->front().field.Address(), slot);
  Call(thread, object, params);
  return use(FText::From(params.Bytes().first(FText::kSize)));
}

Result<std::size_t> CopyText(GameThread thread, const TextToString& convert, const FText& text,
                             std::span<char16_t> into) {
  thread.Check();
  if (const auto ready = convert.library->Group().Ready(); !ready) {
    return std::unexpected(ready.error());
  }
  const Object library = convert.library->DefaultObject();
  if (!LiveObject(thread, library.Address()) || !convert.library->Is(library)) {
    return Fail("invalid text conversion");
  }
  constexpr int kString = FText::kSize;
  constexpr std::array kConvert = {Expected{.offset = 0,
                                            .size = FText::kSize,
                                            .type = "TextProperty",
                                            .directions = kParm | kOutParm,
                                            .owned = false},
                                   Expected{.offset = kString,
                                            .size = 16,
                                            .type = "StrProperty",
                                            .directions = kDirections,
                                            .owned = true}};
  const auto frame =
      CheckFrame(convert.function, *convert.library, kString + 16, kString, kConvert);
  if (!frame) return std::unexpected(frame.error());
  if (((*frame)[0].flags & kReferenceParm) == 0) return Fail("unsupported text read layout");
  const auto methods = LifetimesOf((*frame)[1].field);
  if (!methods) return std::unexpected(methods.error());

  // The text is borrowed: its bytes alias the caller's owned slot and are never destroyed here.
  Params params(convert.function);
  auto bytes = params.Bytes();
  std::memcpy(bytes.data(), text.Bytes().data(), FText::kSize);
  const auto slot = memory::AddressOf(bytes.subspan(kString).data());
  const Owned result(*methods, (*frame)[1].field.Address(), slot);
  Call(thread, library, params);

  StringHeader header{};
  std::memcpy(&header, bytes.subspan(kString).data(), sizeof(header));
  const auto length = ClaimedLength(header, into.size());
  if (!length) return length;
  if (const auto checked = CheckedBuffer(header); !checked) return std::unexpected(checked.error());
  if (*length == 0) return 0;
  const auto units = memory::CheckedView(header.data, sizeof(char16_t) * *length);
  if (units.size() != sizeof(char16_t) * *length) return Fail("malformed text");
  std::memcpy(into.data(), units.data(), units.size());
  return length;
}

Result<void> WithStringText(GameThread thread, const LabelConversion& convert,
                            std::u16string_view text,
                            const std::function<Result<void>(const FText&)>& use) {
  thread.Check();
  if (text.size() >= std::numeric_limits<int32_t>::max() ||
      text.find(u'\0') != std::u16string_view::npos) {
    return Fail("invalid text input");
  }
  if (const auto ready = convert.library->Group().Ready(); !ready) return ready;
  const Object library = convert.library->DefaultObject();
  if (!LiveObject(thread, library.Address()) || !convert.library->Is(library)) {
    return Fail("invalid text conversion");
  }
  constexpr int kText = sizeof(StringHeader);
  constexpr std::array kConvert = {Expected{.offset = 0,
                                            .size = sizeof(StringHeader),
                                            .type = "StrProperty",
                                            .directions = kParm,
                                            .owned = false},
                                   Expected{.offset = kText,
                                            .size = FText::kSize,
                                            .type = "TextProperty",
                                            .directions = kDirections,
                                            .owned = true}};
  const auto frame =
      CheckFrame(convert.function, *convert.library, kText + FText::kSize, kText, kConvert);
  if (!frame) return std::unexpected(frame.error());
  const auto methods = LifetimesOf((*frame)[1].field);
  if (!methods) return std::unexpected(methods.error());

  // The string is borrowed: the thunk copies it. Its units are the mod's own, wiped on return.
  std::u16string units(text);
  const Wiped wiped(units);
  const auto num = static_cast<int32_t>(units.size() + 1);
  const StringHeader header{.data = memory::AddressOf(units.c_str()), .num = num, .max = num};
  Params params(convert.function);
  auto bytes = params.Bytes();
  std::memcpy(bytes.data(), &header, sizeof(header));
  const auto slot = memory::AddressOf(bytes.subspan(kText).data());
  const Owned result(*methods, (*frame)[1].field.Address(), slot);
  Call(thread, library, params);
  return use(FText::From(bytes.subspan(kText, FText::kSize)));
}

void WipeText(std::span<char16_t> units) {
  for (volatile char16_t& unit : std::span<volatile char16_t>(units.data(), units.size())) {
    unit = u'\0';
  }
}

}  // namespace cvap::ue
