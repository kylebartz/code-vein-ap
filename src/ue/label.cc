// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ue/label.h"

#include <cstdint>
#include <cstring>
#include <expected>
#include <functional>
#include <limits>
#include <string>
#include <string_view>

#include "base/error.h"
#include "base/memory.h"
#include "ue/declare.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::ue {
namespace {
using memory::Address;

// Steam 1.53.93354 property methods, research/native-ui.md "Direct item assignment".
using Lifetime = void (*)(Address property, Address value);
using Assignment = void (*)(Address property, Address destination, Address source);
LabelMethodFinder find_method = nullptr;

struct Methods {
  Lifetime initialize;
  Lifetime destroy;
  Assignment copy;
  Assignment set;
};

// The two fields must be members of this particular nested struct. Two
// unrelated structs can have the same layout and even the same short name.
[[nodiscard]] Result<void> CheckFields(const LabelFields& fields) {
  const auto& inner = fields.name->Owner();
  if (&inner != &fields.icon->Owner() || &inner.Group() != &fields.context->Owner().Group() ||
      !fields.context->Found() || !fields.name->Found() || !fields.icon->Found() ||
      detail::PropertyStruct(Property(fields.context->Found().Address())) != inner.Type()) {
    return Fail("unrelated label fields");
  }
  return {};
}

[[nodiscard]] Result<Methods> ResolveMethods(const LabelFields& fields, Property result) {
  const auto text = memory::Read<Address>(result.Address());
  const auto object = memory::Read<Address>(fields.icon->Found().Address());
  if (find_method == nullptr || text == 0 || object == 0 ||
      text != memory::Read<Address>(fields.name->Found().Address())) {
    return Fail("incompatible label property tables");
  }
  const Methods methods{.initialize = memory::Function<Lifetime>(find_method(text, "initialize")),
                        .destroy = memory::Function<Lifetime>(find_method(text, "destroy")),
                        .copy = memory::Function<Assignment>(find_method(text, "copy")),
                        .set = memory::Function<Assignment>(find_method(object, "set"))};
  if (methods.initialize == nullptr || methods.destroy == nullptr || methods.copy == nullptr ||
      methods.set == nullptr) {
    return Fail("unsupported label property methods");
  }
  return methods;
}

// The native thunk exchanges references with its caller's return slot.
// Never decode the slot through the process-lifetime FText return path.
class Temporary {
 public:
  Temporary(Methods methods, Address property, Address value)
      : destroy_(methods.destroy), property_(property), value_(value) {
    methods.initialize(property_, value_);
  }
  Temporary(const Temporary&) = delete;
  Temporary& operator=(const Temporary&) = delete;
  Temporary(Temporary&&) = delete;
  Temporary& operator=(Temporary&&) = delete;
  ~Temporary() { destroy_(property_, value_); }

 private:
  Lifetime destroy_;
  Address property_;
  Address value_;
};

// Steam 1.53.93354 KismetTextLibrary parameters, research/native-ui.md.
// Only a borrowed input and one owned, non-POD return are supported.
struct Frame {
  std::string input;
  Property result;
};

[[nodiscard]] Result<Frame> ReturnSlot(GameThread thread, const LabelFields& fields) {
  const Function fn = fields.function;
  const auto info = ReadFunctionInfo(fn);
  const auto params = Properties(fn);
  constexpr uint64_t kDirections = 0x580;
  constexpr uint64_t kTrivial = (1ULL << 30) | (1ULL << 36);
  const Object receiver = fields.library->DefaultObject();
  if (!LiveObject(thread, receiver.Address()) || !fields.library->Is(receiver) ||
      info.native == 0 || Outer(fn) != fields.library->Type() || info.parms_size != 40 ||
      info.return_offset != 16 || params.size() != 2 || params[0].offset != 0 ||
      params[1].offset != 16 || params[0].array_dim != 1 || params[1].array_dim != 1 ||
      Outer(params[0].field) != fn || Outer(params[1].field) != fn ||
      (params[0].flags & kDirections) != 0x80 ||
      (params[1].flags & (kDirections | kTrivial)) != kDirections) {
    return Fail("unsupported text conversion layout");
  }
  return Frame{.input = params[0].name, .result = params[1].field};
}

// FText owns two pointers and a flags word. Exclude its trailing padding
// from the comparison (research/native-ui.md, "Who keeps the pickup label").
struct TextValue {
  Address data;
  Address reference;
  uint32_t flags;
  bool operator==(const TextValue&) const = default;
};
static_assert(sizeof(TextValue) == FText::kSize);

[[nodiscard]] Result<void> Apply(GameThread thread, const LabelFields& fields, Methods methods,
                                 Object item, Object texture, const TextValue& converted,
                                 Address from) {
  if (!LiveObject(thread, item.Address()) || IsTemplate(item) ||
      ClassOf(item) != fields.context->Owner().Type() || !LiveObject(thread, texture.Address()) ||
      IsTemplate(texture) || fields.texture == nullptr || !fields.texture->Is(texture)) {
    return Fail("invalid private label target");
  }

  const auto size = static_cast<std::size_t>(StructSize(fields.context->Owner().Type()));
  if (size < sizeof(TextValue) || fields.text_offset > size - sizeof(TextValue) ||
      fields.icon_offset > size - sizeof(Address) ||
      size > std::numeric_limits<Address>::max() - item.Address() ||
      memory::CheckedView(item.Address(), size).size() != size) {
    return Fail("inaccessible label target");
  }

  const auto to = item.Address() + fields.text_offset;
  const auto image = item.Address() + fields.icon_offset;
  methods.copy(fields.name->Found().Address(), to, from);
  if (memory::Read<TextValue>(to) != converted) return Fail("display name copy did not match");
  methods.set(fields.icon->Found().Address(), image, texture.Address());
  if (memory::Read<Address>(image) != texture.Address()) return Fail("display icon did not match");
  return {};
}
}  // namespace

void SetLabelMethodFinder(LabelMethodFinder finder) { find_method = finder; }

Result<void> AssignLabel(GameThread thread, const LabelFields& fields, std::u16string_view label,
                         Object texture, const std::function<Result<Object>()>& create) {
  thread.Check();
  if (label.empty() || label.size() >= std::numeric_limits<int32_t>::max() ||
      label.find(u'\0') != std::u16string_view::npos) {
    return Fail("invalid display label");
  }
  if (const auto ready = fields.library->Group().Ready(); !ready) return ready;
  if (const auto ready = fields.context->Owner().Group().Ready(); !ready) return ready;

  if (const auto checked = CheckFields(fields); !checked) return checked;
  const auto frame = ReturnSlot(thread, fields);
  if (!frame) return std::unexpected(frame.error());
  const auto methods = ResolveMethods(fields, frame->result);
  if (!methods) return std::unexpected(methods.error());

  Params params(fields.function);
  const std::u16string input(label);
  const auto length = static_cast<int32_t>(input.size() + 1);
  struct String {
    Address data;
    int32_t num, capacity;
  };
  const auto set = params.Set(
      frame->input,
      String{.data = memory::AddressOf(input.c_str()), .num = length, .capacity = length});
  if (!set) return set;

  auto bytes = params.Bytes().subspan(16);
  const Address slot = memory::AddressOf(bytes.data());
  const Temporary temp(*methods, frame->result.Address(), slot);
  TextValue initial{};
  std::memcpy(&initial, bytes.data(), sizeof(initial));
  Call(thread, fields.library->DefaultObject(), params);
  TextValue converted{};
  std::memcpy(&converted, bytes.data(), sizeof(converted));
  if (converted.data == 0 || converted.reference == 0 || converted == initial) {
    return Fail("missing converted label");
  }

  const auto item = create();
  if (!item) return std::unexpected(item.error());
  return Apply(thread, fields, *methods, *item, texture, converted, slot);
}
}  // namespace cvap::ue
