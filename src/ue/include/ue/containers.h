// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The engine's value types and containers, read in place from game memory: FName, FString,
// TArray, TSet and TMap as UE 4.18 lays them out, checked in the live game (research/engine.md,
// "Containers"). Each is a handle to the container where the game keeps it; reading one copies
// nothing until an element is read. Read them on the game thread, like the object that holds them
// (threads.md). Writing comes with granting.
#ifndef SRC_UE_INCLUDE_UE_CONTAINERS_H_
#define SRC_UE_INCLUDE_UE_CONTAINERS_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

#include "base/memory.h"
#include "ue/ue.h"

namespace cvap::ue {

// An FName as stored: its ComparisonIndex and Number.
struct FName {
  int32_t index = 0;
  int32_t number = 0;

  [[nodiscard]] std::string Text() const { return Name(index, number); }
  bool operator==(const FName&) const = default;
};

// `object`'s name as the engine keeps it (NamePrivate).
[[nodiscard]] FName NameOf(Object object);

// Whether `name` reads as `text`, as Name prints it (a Number above 0 as its _<Number - 1>
// suffix). Compared in place, stopping at the first difference, so it copies nothing; nothing if
// the name can't be read.
[[nodiscard]] std::optional<bool> NameIs(FName name, std::string_view text);

// An FString: a TArray<TCHAR> of UTF-16 characters whose Num counts the NUL.
class FString {
 public:
  constexpr FString() = default;
  constexpr explicit FString(memory::Address address) : address_(address) {}

  [[nodiscard]] constexpr memory::Address Address() const { return address_; }
  // The characters, without the NUL: 0 for an empty string, which has no buffer.
  [[nodiscard]] int Length() const;
  [[nodiscard]] std::u16string Wide() const;
  [[nodiscard]] std::string Text() const { return ToUtf8(Wide()); }  // UTF-8
  // Whether it holds `text`, read without copying it.
  [[nodiscard]] bool Is(std::u16string_view text) const;
  // Whether it holds the ASCII `text`, each character compared as UTF-16, without copying it.
  [[nodiscard]] bool Is(std::string_view text) const;
  // Copies as many characters as fit into `to`, without allocating (for a hook's observer);
  // returns the whole length, which is more than to.size() if it didn't fit.
  [[nodiscard]] int Copy(std::span<char16_t> to) const;

 private:
  memory::Address address_ = 0;
};

// How an element of type T is read from the game's memory at an address: a number or a bool as
// itself, an object pointer as its handle, an FName as its two indices, an FString as a handle to
// it. A type the containers hold provides Read; their element sizes come from reflection.
template <typename T>
struct Element;

template <typename T>
  requires std::is_arithmetic_v<T> && (!std::is_same_v<T, bool>)
struct Element<T> {
  static T Read(memory::Address address) { return memory::Read<T>(address); }
};
template <>
struct Element<bool> {  // a whole bool: a byte, true unless 0
  static bool Read(memory::Address address) { return memory::Read<uint8_t>(address) != 0; }
};
template <>
struct Element<Object> {
  static Object Read(memory::Address address) {
    return Object(memory::Read<memory::Address>(address));
  }
};
template <>
struct Element<FName> {
  static FName Read(memory::Address address) {
    return {.index = memory::Read<int32_t>(address), .number = memory::Read<int32_t>(address + 4)};
  }
};
template <>
struct Element<FString> {
  static FString Read(memory::Address address) { return FString(address); }
};

// Layouts as UE 4.18 has them (research/engine.md, "Containers").
namespace layout {
// TArray: Data, Num, Max.
inline constexpr std::size_t kArrayData = 0;
inline constexpr std::size_t kArrayNum = 8;
inline constexpr std::size_t kArrayMax = 12;

// An empty FString for calls that borrow its native header by reference.
alignas(memory::Address) inline constexpr std::array<std::byte,
                                                     kArrayMax + sizeof(int32_t)> kEmptyFString{};
}  // namespace layout

// A TArray<E>: `stride` bytes per element (the inner property's ElementSize).
template <typename E>
class TArray {
 public:
  TArray() = default;
  TArray(memory::Address address, std::size_t stride) : address_(address), stride_(stride) {}

  [[nodiscard]] memory::Address Address() const { return address_; }
  [[nodiscard]] int Num() const { return memory::Read<int32_t>(address_ + layout::kArrayNum); }
  [[nodiscard]] bool Empty() const { return Num() <= 0; }
  // Element `index`, which must be below Num().
  [[nodiscard]] E operator[](int index) const {
    return Element<E>::Read(Data() + (static_cast<std::size_t>(index) * stride_));
  }

  class Iterator {
   public:
    using value_type = E;
    using difference_type = std::ptrdiff_t;
    Iterator() = default;
    Iterator(const TArray* array, int index) : array_(array), index_(index) {}
    E operator*() const { return (*array_)[index_]; }
    Iterator& operator++() {
      ++index_;
      return *this;
    }
    Iterator operator++(int) {
      Iterator before = *this;
      ++index_;
      return before;
    }
    bool operator==(const Iterator& other) const { return index_ == other.index_; }

   private:
    const TArray* array_ = nullptr;
    int index_ = 0;
  };
  [[nodiscard]] Iterator begin() const { return {this, 0}; }
  [[nodiscard]] Iterator end() const { return {this, Num() > 0 ? Num() : 0}; }

 private:
  [[nodiscard]] memory::Address Data() const {
    return memory::Read<memory::Address>(address_ + layout::kArrayData);
  }

  memory::Address address_ = 0;
  std::size_t stride_ = 0;
};

// The slots of a TSet's (or TMap's) sparse array: a TArray of elements, and a bit per slot that is
// set when the slot holds an element (a removed one holds free-list links instead).
class SparseSlots {
 public:
  SparseSlots() = default;
  SparseSlots(memory::Address address, std::size_t element_size)
      : address_(address), element_size_(element_size) {}

  [[nodiscard]] int Slots() const;  // occupied or not
  [[nodiscard]] int Num() const;    // occupied: Slots() less the free ones
  [[nodiscard]] bool Occupied(int slot) const;
  // The element in `slot`, which must be below Slots().
  [[nodiscard]] memory::Address At(int slot) const;
  // The first occupied slot from `slot` on, or Slots().
  [[nodiscard]] int NextOccupied(int slot) const;

 private:
  memory::Address address_ = 0;
  std::size_t element_size_ = 0;
};

// Where a set's or a map's element puts its parts, as reflection gives it (FScriptSetLayout,
// FScriptMapLayout): the value's offset in a map's element, and an element's size.
struct SetLayout {
  std::size_t element_size = 0;
};
struct MapLayout {
  std::size_t value_offset = 0;
  std::size_t element_size = 0;
};

// Iterates the occupied slots of a set or map, reading each with read(element address).
template <typename Value, typename ReadFn>
class SlotIterator {
 public:
  using value_type = Value;
  using difference_type = std::ptrdiff_t;
  SlotIterator() = default;
  SlotIterator(const SparseSlots* slots, int slot, ReadFn read)
      : slots_(slots), slot_(slots->NextOccupied(slot)), read_(read) {}
  Value operator*() const { return read_(slots_->At(slot_)); }
  SlotIterator& operator++() {
    slot_ = slots_->NextOccupied(slot_ + 1);
    return *this;
  }
  SlotIterator operator++(int) {
    SlotIterator before = *this;
    ++*this;
    return before;
  }
  bool operator==(const SlotIterator& other) const { return slot_ == other.slot_; }

 private:
  const SparseSlots* slots_ = nullptr;
  int slot_ = 0;
  ReadFn read_{};
};

// A TSet<E>: its elements in slot order (not sorted, not hashed).
template <typename E>
class TSet {
 public:
  TSet() = default;
  TSet(memory::Address address, SetLayout layout)
      : address_(address), slots_(address, layout.element_size) {}

  [[nodiscard]] memory::Address Address() const { return address_; }
  [[nodiscard]] int Num() const { return slots_.Num(); }
  [[nodiscard]] bool Empty() const { return Num() <= 0; }

  struct ReadElement {
    E operator()(memory::Address element) const { return Element<E>::Read(element); }
  };
  using Iterator = SlotIterator<E, ReadElement>;
  [[nodiscard]] Iterator begin() const { return {&slots_, 0, {}}; }
  [[nodiscard]] Iterator end() const { return {&slots_, slots_.Slots(), {}}; }

 private:
  memory::Address address_ = 0;
  SparseSlots slots_;
};

// A TMap<K, V>: a TSet of key-value pairs; its entries in slot order.
template <typename K, typename V>
class TMap {
 public:
  struct Entry {
    K key;
    V value;
  };

  TMap() = default;
  TMap(memory::Address address, MapLayout layout)
      : address_(address),
        slots_(address, layout.element_size),
        value_offset_(layout.value_offset) {}

  [[nodiscard]] memory::Address Address() const { return address_; }
  [[nodiscard]] int Num() const { return slots_.Num(); }
  [[nodiscard]] bool Empty() const { return Num() <= 0; }

  // By slot, as the map keeps them (an entry stays in its slot until it is removed): how many
  // slots, occupied or not; whether one holds an entry; and the entry in an occupied one, which
  // must be below Slots().
  [[nodiscard]] int Slots() const { return slots_.Slots(); }
  [[nodiscard]] bool Occupied(int slot) const { return slots_.Occupied(slot); }
  [[nodiscard]] Entry At(int slot) const { return ReadEntry{value_offset_}(slots_.At(slot)); }

  struct ReadEntry {
    std::size_t value_offset = 0;
    Entry operator()(memory::Address element) const {
      return {.key = Element<K>::Read(element), .value = Element<V>::Read(element + value_offset)};
    }
  };
  using Iterator = SlotIterator<Entry, ReadEntry>;
  [[nodiscard]] Iterator begin() const { return {&slots_, 0, ReadEntry{value_offset_}}; }
  [[nodiscard]] Iterator end() const { return {&slots_, slots_.Slots(), ReadEntry{value_offset_}}; }

 private:
  memory::Address address_ = 0;
  SparseSlots slots_;
  std::size_t value_offset_ = 0;
};

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_CONTAINERS_H_
