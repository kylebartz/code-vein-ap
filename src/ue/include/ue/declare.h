// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Declarations of the game's types: the classes and structs a module binds, by name, with each
// property and function it uses and the C++ type it expects. Resolve finds them all by reflection
// once per load of the DLL and checks every type and size, so a call site holds no name and no
// offset, and a wrong one is one log line instead of a crash.
//
//   struct CharacterHelper : ue::Bind {
//     explicit CharacterHelper(ue::Declarations& group) : Bind(group, "CharacterHelper") {}
//     ue::StaticFunction<float(ue::Object target)> get_health{*this, "GetHealth", {"target"}};
//   };
//
// A module keeps its group and its binds in one object, made on first use and never destroyed
// (they hold vectors, and Google's guide allows no global with a destructor). Resolve runs on the
// game thread at the engine's first tick; until a group is Ready(), its accessors must not be
// used: a type checks its group in the function that finds it. Everything here is read and called
// on the game thread.
#ifndef SRC_UE_INCLUDE_UE_DECLARE_H_
#define SRC_UE_INCLUDE_UE_DECLARE_H_

#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <format>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/error.h"
#include "base/memory.h"
#include "ue/containers.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::ue {

class Bind;
class Declarations;

// What reflection says of a property that the C++ type needs to read it: a bitfield bool's mask,
// a container's element stride or layout.
struct Shape {
  uint8_t bit_mask = 0xFF;
  std::size_t stride = 0;
  MapLayout map;
  SetLayout set;
  std::size_t size = 0;  // a struct's bytes, for a struct argument
};

// What reflection must say of a property for it to hold a T: its property class and element size,
// and for a container or struct, what it holds. Check returns how to read it, or says what
// doesn't match. Declared in the C++ type's own words ("TMap<FString, bool>") by Name.
template <typename T>
struct Reflected;

namespace detail {

// A property of class `type` and `size` bytes, or the error that says what it is instead.
[[nodiscard]] Result<Shape> CheckProperty(Property property, std::string_view type,
                                          std::size_t size, std::string_view declared);

// The parts of a container or struct property (UE 4.18's layouts: research/engine.md).
[[nodiscard]] Property ArrayInner(Property array);
[[nodiscard]] Property MapKey(Property map);
[[nodiscard]] Property MapValue(Property map);
[[nodiscard]] MapLayout ReadMapLayout(Property map);
[[nodiscard]] Property SetElement(Property set);
[[nodiscard]] SetLayout ReadSetLayout(Property set);
[[nodiscard]] Struct PropertyStruct(Property structure);

// A number, read and written as itself; Names has its property class and the declaration's word
// for it (kProperty, kName).
template <typename T, typename Names>
struct Number {
  static std::string Name() { return std::string(Names::kName); }
  static Result<Shape> Check(Property property) {
    return CheckProperty(property, Names::kProperty, sizeof(T), Names::kName);
  }
  static T Read(memory::Address at, const Shape& /*shape*/) { return memory::Read<T>(at); }
  using Argument = T;
  static void Encode(std::span<std::byte> to, T value, const Shape& /*shape*/) {
    std::memcpy(to.data(), &value, sizeof(T));
  }
  static T Decode(std::span<const std::byte> from, const Shape& /*shape*/) {
    T value{};
    std::memcpy(&value, from.data(), sizeof(T));
    return value;
  }
  using Raw = T;  // as the game's C++ passes it
  static T FromRaw(Raw raw) { return raw; }
  static Raw ToRaw(T value) { return value; }
};

struct Int8Names {
  static constexpr std::string_view kProperty = "Int8Property";
  static constexpr std::string_view kName = "int8";
};
struct ByteNames {
  static constexpr std::string_view kProperty = "ByteProperty";
  static constexpr std::string_view kName = "uint8";
};
struct IntNames {
  static constexpr std::string_view kProperty = "IntProperty";
  static constexpr std::string_view kName = "int32";
};
struct UInt32Names {
  static constexpr std::string_view kProperty = "UInt32Property";
  static constexpr std::string_view kName = "uint32";
};
struct Int64Names {
  static constexpr std::string_view kProperty = "Int64Property";
  static constexpr std::string_view kName = "int64";
};
struct FloatNames {
  static constexpr std::string_view kProperty = "FloatProperty";
  static constexpr std::string_view kName = "float";
};
struct DoubleNames {
  static constexpr std::string_view kProperty = "DoubleProperty";
  static constexpr std::string_view kName = "double";
};

}  // namespace detail

template <>
struct Reflected<int8_t> : detail::Number<int8_t, detail::Int8Names> {};
template <>
struct Reflected<uint8_t> : detail::Number<uint8_t, detail::ByteNames> {};
template <>
struct Reflected<int32_t> : detail::Number<int32_t, detail::IntNames> {};
template <>
struct Reflected<uint32_t> : detail::Number<uint32_t, detail::UInt32Names> {};
template <>
struct Reflected<int64_t> : detail::Number<int64_t, detail::Int64Names> {};
template <>
struct Reflected<float> : detail::Number<float, detail::FloatNames> {};
template <>
struct Reflected<double> : detail::Number<double, detail::DoubleNames> {};

// A bool: a byte, or a bit of one (a bitfield bool's mask).
template <>
struct Reflected<bool> {
  static std::string Name() { return "bool"; }
  static Result<Shape> Check(Property property);
  static bool Read(memory::Address at, const Shape& shape) {
    return (memory::Read<uint8_t>(at) & shape.bit_mask) != 0;
  }
  using Argument = bool;
  static void Encode(std::span<std::byte> to, bool value, const Shape& shape) {
    const auto byte = std::to_integer<uint8_t>(to[0]);
    to[0] = std::byte(value ? byte | shape.bit_mask : byte & ~shape.bit_mask);
  }
  static bool Decode(std::span<const std::byte> from, const Shape& shape) {
    return (std::to_integer<uint8_t>(from[0]) & shape.bit_mask) != 0;
  }
  using Raw = bool;
  static bool FromRaw(Raw raw) { return raw; }
  static Raw ToRaw(bool value) { return value; }
};

// An object pointer (ObjectProperty), of any class.
template <>
struct Reflected<Object> {
  static std::string Name() { return "Object"; }
  static Result<Shape> Check(Property property) {
    return detail::CheckProperty(property, "ObjectProperty", 8, "Object");
  }
  static Object Read(memory::Address at, const Shape& /*shape*/) {
    return Element<Object>::Read(at);
  }
  using Argument = Object;
  static void Encode(std::span<std::byte> to, Object value, const Shape& /*shape*/) {
    const memory::Address address = value.Address();
    std::memcpy(to.data(), &address, sizeof(address));
  }
  static Object Decode(std::span<const std::byte> from, const Shape& /*shape*/) {
    memory::Address address = 0;
    std::memcpy(&address, from.data(), sizeof(address));
    return Object(address);
  }
  using Raw = void*;  // a UObject*
  static Object FromRaw(Raw raw) { return Object(memory::AddressOf(raw)); }
  static Raw ToRaw(Object value) { return memory::Pointer(value.Address()); }
};

// A class pointer (ClassProperty, a TSubclassOf), as a parameter: Actor:GetComponentByClass's.
template <>
struct Reflected<Class> {
  static std::string Name() { return "Class"; }
  static Result<Shape> Check(Property property) {
    return detail::CheckProperty(property, "ClassProperty", 8, "Class");
  }
  using Argument = Class;
  static void Encode(std::span<std::byte> to, Class value, const Shape& shape) {
    Reflected<Object>::Encode(to, value, shape);
  }
};

template <>
struct Reflected<FName> {
  static std::string Name() { return "FName"; }
  static Result<Shape> Check(Property property) {
    return detail::CheckProperty(property, "NameProperty", 8, "FName");
  }
  static FName Read(memory::Address at, const Shape& /*shape*/) { return Element<FName>::Read(at); }
  using Argument = FName;
  using Raw = FName;
  static FName FromRaw(Raw raw) { return raw; }
  static void Encode(std::span<std::byte> to, FName value, const Shape& /*shape*/) {
    std::memcpy(to.data(), &value, sizeof(value));
  }
  static FName Decode(std::span<const std::byte> from, const Shape& /*shape*/) {
    FName value;
    std::memcpy(&value, from.data(), sizeof(value));
    return value;
  }
};

// An FString: read as a handle to the game's string. As a parameter it is given as text; a
// function that returns one isn't supported (the game would allocate what the mod must free).
template <>
struct Reflected<FString> {
  static std::string Name() { return "FString"; }
  static Result<Shape> Check(Property property) {
    return detail::CheckProperty(property, "StrProperty", 16, "FString");
  }
  static FString Read(memory::Address at, const Shape& /*shape*/) { return FString(at); }
  using Argument = std::u16string_view;  // UTF-16, as TCHAR is
  using Raw = const void*;               // an FString& (or a copy, passed by address)
  static FString FromRaw(Raw raw) { return FString(memory::AddressOf(raw)); }
};

// An FText as a parameter block holds it: a shared reference to the text's data and its flags
// (UE 4.18's FText, 24 bytes). The mod keeps the bytes and never runs FText's copy constructor or
// destructor. A value a call returns keeps the reference the game gave it for the rest of the
// process. An argument is a bitwise copy, and the callee copies it again as C++ does.
class FText {
 public:
  static constexpr std::size_t kSize = 0x18;
  [[nodiscard]] std::span<const std::byte, kSize> Bytes() const { return bytes_; }
  [[nodiscard]] static FText From(std::span<const std::byte> bytes) {
    FText text;
    std::memcpy(text.bytes_.data(), bytes.data(), kSize);
    return text;
  }

 private:
  std::array<std::byte, kSize> bytes_{};
};

template <>
struct Reflected<FText> {
  static std::string Name() { return "FText"; }
  static Result<Shape> Check(Property property) {
    return detail::CheckProperty(property, "TextProperty", FText::kSize, "FText");
  }
  using Argument = FText;
  static void Encode(std::span<std::byte> to, const FText& value, const Shape& /*shape*/) {
    std::memcpy(to.data(), value.Bytes().data(), FText::kSize);
  }
  static FText Decode(std::span<const std::byte> from, const Shape& /*shape*/) {
    return FText::From(from);
  }
};

// The game's enums. A module declares a C++ enum with the values it uses, and says beside it which
// of the game's enums it stands for and what each value is called there:
//
//   enum class CharacterDownType : uint8_t { kNone = 0, kProne = 1 };
//   template <>
//   struct ue::GameEnum<cv::CharacterDownType> {
//     static constexpr std::string_view kName = "ECharacterDownType";
//     static constexpr std::array<ue::EnumValueName<cv::CharacterDownType>, 2> kValues = {
//         {{cv::CharacterDownType::kNone, "None"}, {cv::CharacterDownType::kProne, "Prone"}}};
//   };
//
// It is then a type for a Field or a parameter like a number. Resolve checks each enum once per
// group that uses it: the game's UEnum must have every declared name at the declared value. The
// game's other values (its _MAX, values the mod doesn't use) are no error: a field may hold one,
// and so may the C++ enum, whose underlying type is fixed.
template <typename E>
struct EnumValueName {
  constexpr EnumValueName(E game_value, std::string_view game_name)
      : value(game_value), name(game_name) {}
  E value;
  std::string_view name;  // as the game has it, without the "ECharacterDownType::" prefix
};

template <typename E>
struct GameEnum;

template <typename E>
concept GameEnumType = std::is_enum_v<E> && requires {
  { GameEnum<E>::kName } -> std::convertible_to<std::string_view>;
  GameEnum<E>::kValues;
};

// A declared enum without its C++ type, as Resolve and the inventory see it.
struct EnumEntry {
  std::string_view name;
  int64_t value = 0;
};
struct EnumDeclaration {
  std::string_view name;
  std::span<const EnumEntry> values;
};

namespace detail {

template <GameEnumType E>
struct DeclaredEnum {
  static constexpr auto kEntries = [] {
    std::array<EnumEntry, GameEnum<E>::kValues.size()> entries{};
    for (std::size_t i = 0; i < entries.size(); ++i) {
      entries.at(i) = {.name = GameEnum<E>::kValues.at(i).name,
                       .value = static_cast<int64_t>(GameEnum<E>::kValues.at(i).value)};
    }
    return entries;
  }();
  static constexpr EnumDeclaration kDeclaration{.name = GameEnum<E>::kName, .values = kEntries};
};

// An EnumProperty of the enum named `name` whose underlying property is `size` bytes, or a
// ByteProperty of it (TEnumAsByte) when `size` is 1.
[[nodiscard]] Result<Shape> CheckEnum(Property property, std::string_view name, std::size_t size);

}  // namespace detail

template <GameEnumType E>
struct Reflected<E> {
  using Underlying = std::underlying_type_t<E>;
  static std::string Name() { return std::string(GameEnum<E>::kName); }
  static Result<Shape> Check(Property property) {
    return detail::CheckEnum(property, GameEnum<E>::kName, sizeof(E));
  }
  static E Read(memory::Address at, const Shape& /*shape*/) {
    return static_cast<E>(memory::Read<Underlying>(at));
  }
  using Argument = E;
  static void Encode(std::span<std::byte> to, E value, const Shape& /*shape*/) {
    std::memcpy(to.data(), &value, sizeof(E));
  }
  static E Decode(std::span<const std::byte> from, const Shape& /*shape*/) {
    E value{};
    std::memcpy(&value, from.data(), sizeof(E));
    return value;
  }
  using Raw = E;  // the game's C++ passes an enum class as its underlying integer
  static E FromRaw(Raw raw) { return raw; }
  static Raw ToRaw(E value) { return value; }
};
template <GameEnumType E>
struct Element<E> {
  static E Read(memory::Address address) {
    return static_cast<E>(memory::Read<std::underlying_type_t<E>>(address));
  }
};

// A native out parameter, passed by reference to the implementation. Read during the call.
template <typename T>
class Out {
 public:
  using Value = T;

  Out() = default;  // A zeroed slot for a call through ProcessEvent.
  explicit Out(memory::Address address) : address_(address) {}
  [[nodiscard]] T Read() const { return Element<T>::Read(address_); }

 private:
  memory::Address address_ = 0;
};

template <typename T>
struct Reflected<Out<T>> {
  static std::string Name() { return "out " + Reflected<T>::Name(); }
  static Result<Shape> Check(Property property) {
    constexpr uint64_t kOutParm = 0x100;  // CPF_OutParm (research/engine.md, "Reflection").
    if ((Describe(property).flags & kOutParm) == 0) return Fail("is not an out parameter");
    return Reflected<T>::Check(property);
  }
  using Argument = Out<T>;
  static void Encode(std::span<std::byte> /*to*/, const Argument& /*argument*/,
                     const Shape& /*shape*/) {}
  using Raw = void*;
  static Out<T> FromRaw(Raw raw) { return Out<T>(memory::AddressOf(raw)); }
};

// A struct property whose struct is the one D binds (D has `static constexpr std::string_view
// kName`): a handle to it, whose fields D's Field members read.
template <typename D>
class StructRef {
 public:
  constexpr StructRef() = default;
  constexpr explicit StructRef(memory::Address address) : address_(address) {}
  [[nodiscard]] constexpr memory::Address Address() const { return address_; }

 private:
  memory::Address address_ = 0;
};

namespace detail {
// A StructProperty of the struct named `name`, as big as the struct.
[[nodiscard]] Result<Shape> CheckStruct(Property property, std::string_view name);
}  // namespace detail

template <typename D>
struct Reflected<StructRef<D>> {
  static std::string Name() { return std::string(D::kName); }
  static Result<Shape> Check(Property property) { return detail::CheckStruct(property, D::kName); }
  static StructRef<D> Read(memory::Address at, const Shape& /*shape*/) { return StructRef<D>(at); }
  // As an argument: a bitwise copy of the struct the handle points at, such as another object's
  // field. The callee copies it as C++ does, and the mod's copy is never destroyed, so what the
  // struct holds (an object, a shared pointer) keeps its owner's reference count.
  using Argument = StructRef<D>;
  static void Encode(std::span<std::byte> to, StructRef<D> value, const Shape& shape) {
    const std::span<const std::byte> from = memory::View(value.Address(), shape.size);
    std::memcpy(to.data(), from.data(), from.size());
  }
};

// A struct the mod fills in itself, passed by value: plain data with the game's layout, named
// by kName (`struct AnchorData { ...; static constexpr std::string_view kName = "AnchorData"; }`).
// Resolve checks that the game's struct of that name is exactly as big. It is also read as a
// return value, an out parameter or a field, a copy of the game's bytes
// (Actor:K2_GetActorLocation's FVector).
template <typename T>
concept PlainStruct = std::is_trivially_copyable_v<T> && std::is_standard_layout_v<T> && requires {
  { T::kName } -> std::convertible_to<std::string_view>;
};

template <PlainStruct T>
struct Reflected<T> {
  static std::string Name() { return std::string(T::kName); }
  static Result<Shape> Check(Property property) {
    const Result<Shape> shape = detail::CheckStruct(property, T::kName);
    if (shape && shape->size != sizeof(T)) {
      return Fail(std::format("is {} bytes, declared {}", shape->size, sizeof(T)));
    }
    return shape;
  }
  using Argument = T;
  static void Encode(std::span<std::byte> to, const T& value, const Shape& /*shape*/) {
    std::memcpy(to.data(), &value, sizeof(T));
  }
  static T Decode(std::span<const std::byte> from, const Shape& /*shape*/) {
    T value{};
    std::memcpy(&value, from.first(sizeof(T)).data(), sizeof(T));
    return value;
  }
  static T Read(memory::Address at, const Shape& shape) {
    return Decode(memory::View(at, sizeof(T)), shape);
  }
};
template <typename D>
struct Element<StructRef<D>> {
  static StructRef<D> Read(memory::Address address) { return StructRef<D>(address); }
};

namespace detail {
// A container property of `type` (ArrayProperty, SetProperty, MapProperty) and `size` bytes.
[[nodiscard]] Result<void> CheckContainer(Property property, std::string_view type,
                                          std::size_t size, std::string_view declared);
// "<what> of <declared>: <error>": a container's part that didn't match.
[[nodiscard]] Error PartError(std::string_view declared, std::string_view part, const Error& error);
}  // namespace detail

template <typename E>
struct Reflected<TArray<E>> {
  static std::string Name() { return "TArray<" + Reflected<E>::Name() + ">"; }
  static Result<Shape> Check(Property property) {
    if (Result<void> checked = detail::CheckContainer(property, "ArrayProperty", 16, Name());
        !checked) {
      return std::unexpected(checked.error());
    }
    const Property inner = detail::ArrayInner(property);
    const Result<Shape> element = ContainedElement(inner);
    if (!element) return std::unexpected(detail::PartError(Name(), "element", element.error()));
    return Shape{.bit_mask = 0xFF,
                 .stride = static_cast<std::size_t>(Describe(inner).size),
                 .map = {},
                 .set = {},
                 .size = 0};
  }
  static TArray<E> Read(memory::Address at, const Shape& shape) {
    return TArray<E>(at, shape.stride);
  }

  // An element as the container holds it: a whole bool, not a bit.
  static Result<Shape> ContainedElement(Property inner);
};

template <typename E>
struct Reflected<TSet<E>> {
  static std::string Name() { return "TSet<" + Reflected<E>::Name() + ">"; }
  static Result<Shape> Check(Property property) {
    if (Result<void> checked = detail::CheckContainer(property, "SetProperty", 0x50, Name());
        !checked) {
      return std::unexpected(checked.error());
    }
    const Result<Shape> element =
        Reflected<TArray<E>>::ContainedElement(detail::SetElement(property));
    if (!element) return std::unexpected(detail::PartError(Name(), "element", element.error()));
    return Shape{.bit_mask = 0xFF,
                 .stride = 0,
                 .map = {},
                 .set = detail::ReadSetLayout(property),
                 .size = 0};
  }
  static TSet<E> Read(memory::Address at, const Shape& shape) { return TSet<E>(at, shape.set); }
};

template <typename K, typename V>
struct Reflected<TMap<K, V>> {
  static std::string Name() {
    return "TMap<" + Reflected<K>::Name() + ", " + Reflected<V>::Name() + ">";
  }
  static Result<Shape> Check(Property property) {
    if (Result<void> checked = detail::CheckContainer(property, "MapProperty", 0x50, Name());
        !checked) {
      return std::unexpected(checked.error());
    }
    const Result<Shape> key = Reflected<TArray<K>>::ContainedElement(detail::MapKey(property));
    if (!key) return std::unexpected(detail::PartError(Name(), "key", key.error()));
    const Result<Shape> value = Reflected<TArray<V>>::ContainedElement(detail::MapValue(property));
    if (!value) return std::unexpected(detail::PartError(Name(), "value", value.error()));
    return Shape{.bit_mask = 0xFF,
                 .stride = 0,
                 .map = detail::ReadMapLayout(property),
                 .set = {},
                 .size = 0};
  }
  static TMap<K, V> Read(memory::Address at, const Shape& shape) {
    return TMap<K, V>(at, shape.map);
  }
};

template <typename E>
Result<Shape> Reflected<TArray<E>>::ContainedElement(Property inner) {
  const Result<Shape> element = Reflected<E>::Check(inner);
  if (!element) return element;
  if constexpr (std::is_same_v<E, bool>) {
    if (element->bit_mask != 0xFF) return Fail("a bitfield bool, not a whole one");
  }
  return element;
}

template <>
struct Reflected<void> {
  static std::string Name() { return "void"; }
  using Raw = void;
};

// A property or function of a bound type, found by name when its group resolves.
class Member {
 public:
  Member(Bind& owner, std::string_view name);
  Member(const Member&) = delete;
  Member& operator=(const Member&) = delete;
  Member(Member&&) = delete;
  Member& operator=(Member&&) = delete;
  virtual ~Member() = default;

  [[nodiscard]] const Bind& Owner() const { return owner_; }
  [[nodiscard]] std::string_view Name() const { return name_; }
  // "Class.Property" or "Class:Function", as the log and the inventory name it.
  [[nodiscard]] std::string FullName() const;
  // The C++ type it was declared with: "TMap<FString, bool>", "bool(Object target)".
  [[nodiscard]] virtual std::string Declared() const = 0;
  [[nodiscard]] virtual bool IsFunction() const = 0;
  // What it resolved to: the property or function; empty before, or if it failed.
  [[nodiscard]] Object Found() const { return found_; }
  // Why it didn't resolve; empty if it did.
  [[nodiscard]] const std::string& Problem() const { return problem_; }

  // Finds this member in `owner`, its bound type, and checks it; the error says what didn't match.
  // Resolve's: not for other callers.
  [[nodiscard]] virtual Result<void> Find(Struct owner) = 0;
  void SetOutcome(Object found, std::string problem) {
    found_ = found;
    problem_ = std::move(problem);
  }

  // Adds an enum its type uses to its group, for Resolve to check once. Its constructor's.
  void UsesEnum(const EnumDeclaration& declaration);

 private:
  Bind& owner_;
  std::string_view name_;
  Object found_;
  std::string problem_;
};

// A class (or a script struct) a module binds, by its short name, and the members it uses.
class Bind {
 public:
  enum class Kind : uint8_t { kClass, kStruct };

  Bind(Declarations& group, std::string_view name, Kind kind = Kind::kClass);
  Bind(const Bind&) = delete;
  Bind& operator=(const Bind&) = delete;
  Bind(Bind&&) = delete;
  Bind& operator=(Bind&&) = delete;
  ~Bind() = default;

  [[nodiscard]] const Declarations& Group() const { return group_; }
  [[nodiscard]] std::string_view Name() const { return name_; }
  [[nodiscard]] Kind TypeKind() const { return kind_; }
  [[nodiscard]] std::span<Member* const> Members() const { return members_; }

  // After resolving: the class or struct, and a class's default object (where its static
  // functions are called); empty before, or if it wasn't found.
  [[nodiscard]] Struct Type() const { return type_; }
  [[nodiscard]] Object DefaultObject() const { return default_object_; }
  // True if `object` is an instance of the bound class or a subclass.
  [[nodiscard]] bool Is(Object object) const;

  // Why the type wasn't found; empty if it was. Resolve's.
  [[nodiscard]] const std::string& Problem() const { return problem_; }
  void SetOutcome(Struct type, Object default_object, std::string problem);

 private:
  friend class Member;  // a member adds itself

  Declarations& group_;
  std::string_view name_;
  Kind kind_;
  std::vector<Member*> members_;
  Struct type_;
  Object default_object_;
  std::string problem_;
};

// A module's declarations, resolved and refused as one: a type that uses any of them checks
// Ready() first.
class Declarations {
 public:
  explicit Declarations(std::string_view name) : name_(name) {}
  Declarations(const Declarations&) = delete;
  Declarations& operator=(const Declarations&) = delete;
  Declarations(Declarations&&) = delete;
  Declarations& operator=(Declarations&&) = delete;
  ~Declarations() = default;

  [[nodiscard]] std::string_view Name() const { return name_; }
  [[nodiscard]] std::span<Bind* const> Binds() const { return binds_; }

  // An enum the group's members use, once however many use it, and what it resolved to.
  struct UsedEnum {
    const EnumDeclaration* declaration = nullptr;
    Enum found;            // empty before, or if no enum has its name
    std::string problems;  // what didn't match, "; " between them; empty if all did
  };
  [[nodiscard]] std::span<const UsedEnum> Enums() const { return enums_; }

  // Succeeds once Resolve found every declaration of the group; else says it hasn't run yet, or how
  // many declarations failed (each was logged).
  [[nodiscard]] Result<void> Ready() const;
  // Resolve's: how many declarations failed (-1 before it ran), and what each enum resolved to.
  void SetFailures(int failures) { failures_ = failures; }
  void SetEnumOutcome(std::size_t index, Enum found, std::string problems);

 private:
  friend class Bind;    // a bind adds itself
  friend class Member;  // a member adds the enums it uses

  std::string_view name_;
  std::vector<Bind*> binds_;
  std::vector<UsedEnum> enums_;
  int failures_ = -1;
};

// What Resolve found wrong, and what it cost (docs/standards/performance.md): one error per
// declaration that failed, "<group>: <declaration>: <what>", for the caller to log, and how long
// each part took.
struct Resolution {
  std::vector<Error> errors;
  int objects = 0;                      // objects walked (what the walk's cost grows with)
  std::chrono::nanoseconds types{0};    // the walk of the object array for the bound types
  std::chrono::nanoseconds members{0};  // the members, from the types found
};

// Finds every class, struct, property and function the groups declare, by reflection, and checks
// each against its declaration; a group with any failure is refused (Ready fails). Resolving again
// (after a hot reload, a new load of the DLL) starts over.
[[nodiscard]] Resolution Resolve(GameThread game_thread, std::span<Declarations* const> groups);

namespace detail {

// The game enums a declared type uses, added to its member's group: itself, or a container's.
template <typename T>
struct EnumsOf {
  static void Add(Member& /*member*/) {}
};
template <GameEnumType E>
struct EnumsOf<E> {
  static void Add(Member& member) { member.UsesEnum(DeclaredEnum<E>::kDeclaration); }
};
template <typename T>
struct EnumsOf<Out<T>> : EnumsOf<T> {};
template <typename E>
struct EnumsOf<TArray<E>> : EnumsOf<E> {};
template <typename E>
struct EnumsOf<TSet<E>> : EnumsOf<E> {};
template <typename K, typename V>
struct EnumsOf<TMap<K, V>> {
  static void Add(Member& member) {
    EnumsOf<K>::Add(member);
    EnumsOf<V>::Add(member);
  }
};

}  // namespace detail

// A property of the bound type, read as a T through base/memory.
template <typename T>
class Field : public Member {
 public:
  Field(Bind& owner, std::string_view name) : Member(owner, name) {
    detail::EnumsOf<T>::Add(*this);
  }

  // The field of `object` (an instance of the bound class) or of a struct (StructRef).
  template <typename Handle>
  [[nodiscard]] T Read(Handle holder) const {
    return Reflected<T>::Read(holder.Address() + offset_, shape_);
  }

  [[nodiscard]] std::string Declared() const override { return Reflected<T>::Name(); }
  [[nodiscard]] bool IsFunction() const override { return false; }
  [[nodiscard]] Result<void> Find(Struct owner) override;

 private:
#ifdef CVAP_DEV
  // The private label writer uses the same validated offsets as Read.
  friend struct LabelFields;
#endif
  std::size_t offset_ = 0;
  Shape shape_;
};

#ifdef CVAP_DEV
namespace detail {
[[nodiscard]] Result<void> CheckDirectField(Struct owner, Property field, const Bind* target);
}  // namespace detail

// A single, non-overlapping field declared directly by its owner. Struct and
// object fields must match the exact target bind. A text field must have
// nontrivial copy and destruction. Resolve checks this on the game thread.
template <typename T>
class DirectField final : public Field<T> {
 public:
  DirectField(Bind& owner, std::string_view name)
    requires std::same_as<T, FText>
      : Field<T>(owner, name) {}

  DirectField(Bind& owner, std::string_view name, const Bind& target)
      : Field<T>(owner, name), target_(&target) {}

  [[nodiscard]] Result<void> Find(Struct owner) override {
    const auto found = Field<T>::Find(owner);
    if (!found) return found;
    return detail::CheckDirectField(owner, Property(this->Found().Address()), target_);
  }

 private:
  friend struct LabelFields;
  const Bind* target_ = nullptr;
};
#endif

namespace detail {

// A function's parameter or return value as reflection has it.
struct Parameter {
  std::string name;
  Property property;
  std::size_t offset = 0;
};

// The function `name` of `owner` or a super, its flags checked against `is_static`, and its
// parameters (in order, without the return value) and return value; fails with what didn't match.
struct FoundFunction {
  Function function;
  std::vector<Parameter> parameters;
  Parameter return_value;  // property empty without one
};
[[nodiscard]] Result<FoundFunction> FindFunctionOf(Struct owner, std::string_view name,
                                                   bool is_static);

// "bool(Object target, int32 index)": a signature in the declaration's words.
template <typename R, typename... A>
std::string Signature(const std::array<std::string_view, sizeof...(A)>& names) {
  const std::array<std::string, sizeof...(A)> types = {Reflected<A>::Name()...};
  std::string out = Reflected<R>::Name() + "(";
  for (std::size_t i = 0; i < types.size(); ++i) {
    out += std::format("{}{} {}", i > 0 ? ", " : "", types.at(i), names.at(i));
  }
  return out + ")";
}

// Checks the found parameters and return value against the declared ones; fills the shapes.
template <typename R, typename... A>
Result<void> CheckSignature(const FoundFunction& found,
                            const std::array<std::string_view, sizeof...(A)>& names,
                            std::array<Shape, sizeof...(A)>& shapes, Shape& return_shape);

// Calls `function` on `object` through ProcessEvent with the encoded arguments, and decodes its
// return value.
[[nodiscard]] std::vector<std::byte> CallWith(
    GameThread game_thread, Object object, Function function,
    const std::function<void(std::span<std::byte>)>& encode);

}  // namespace detail

// A function of the bound class, called through ProcessEvent with typed arguments: R(A...) names
// its return and parameter types, and `parameters` their names, as reflection must have them.
// Static is a static function, called on the class's default object; otherwise a member function,
// called on an instance.
template <typename Signature, bool Static>
class FunctionDeclaration;

template <typename R, typename... A, bool Static>
class FunctionDeclaration<R(A...), Static> : public Member {
 public:
  FunctionDeclaration(Bind& owner, std::string_view name,
                      std::array<std::string_view, sizeof...(A)> parameters)
      : Member(owner, name), names_(parameters) {
    (detail::EnumsOf<A>::Add(*this), ...);
    detail::EnumsOf<R>::Add(*this);
  }

  [[nodiscard]] std::string Declared() const override {
    return (Static ? "static " : "") + detail::Signature<R, A...>(names_);
  }
  [[nodiscard]] bool IsFunction() const override { return true; }
  [[nodiscard]] Result<void> Find(Struct owner) override;

  // The UFunction, after resolving.
  [[nodiscard]] ue::Function Get() const { return found_.function; }
  // The C++ function its native exec thunk calls (research/engine.md, "Hooking a native
  // function"), found by the thunk's pattern in build/; fails if it isn't native or the pattern
  // isn't there. A member function's is the bound class's, from its default object's vtable: a
  // native subclass that overrides it has its own (a Blueprint subclass shares the native one).
  [[nodiscard]] Result<memory::Address> Implementation() const;

 protected:
  [[nodiscard]] R CallOn(GameThread game_thread, Object object,
                         const typename Reflected<A>::Argument&... arguments) const;

  template <std::size_t... Outputs>
  [[nodiscard]] auto CallReadingOn(GameThread game_thread, Object object,
                                   const typename Reflected<A>::Argument&... arguments) const {
    const auto block = CallBlock(game_thread, object, found_, shapes_, arguments...);
    if constexpr (std::is_void_v<R>) {
      return std::tuple{ReadOutput<Outputs>(block)...};
    } else {
      return std::tuple{ReadReturn(block), ReadOutput<Outputs>(block)...};
    }
  }

  [[nodiscard]] Result<R> DispatchOn(GameThread game_thread, Object object,
                                     const typename Reflected<A>::Argument&... arguments) const
    requires(!Static && !std::is_void_v<R>)
  {
    game_thread.Check();
    if (!Get() || !object) return Fail("event or receiver is unavailable");

    const auto found = detail::FindFunctionOf(ClassOf(object), Name(), false);
    if (!found) return std::unexpected(found.error());
    std::array<Shape, sizeof...(A)> shapes{};
    Shape result_shape;
    if (const auto checked = detail::CheckSignature<R, A...>(*found, names_, shapes, result_shape);
        !checked) {
      return std::unexpected(checked.error());
    }

    const auto block = CallBlock(game_thread, object, *found, shapes, arguments...);
    return Reflected<R>::Decode(std::span(block).subspan(found->return_value.offset), result_shape);
  }

 private:
  [[nodiscard]] static std::vector<std::byte> CallBlock(
      GameThread game_thread, Object object, const detail::FoundFunction& found,
      const std::array<Shape, sizeof...(A)>& shapes,
      const typename Reflected<A>::Argument&... arguments);

  [[nodiscard]] R ReadReturn(std::span<const std::byte> block) const
    requires(!std::is_void_v<R>)
  {
    return Reflected<R>::Decode(block.subspan(found_.return_value.offset), return_shape_);
  }

  template <std::size_t Index>
  [[nodiscard]] auto ReadOutput(std::span<const std::byte> block) const {
    using Value = typename std::tuple_element_t<Index, std::tuple<A...>>::Value;
    return Reflected<Value>::Decode(block.subspan(found_.parameters.at(Index).offset),
                                    shapes_.at(Index));
  }

  std::array<std::string_view, sizeof...(A)> names_;
  detail::FoundFunction found_;
  std::array<Shape, sizeof...(A)> shapes_{};
  Shape return_shape_;
};

template <typename Signature>
class StaticFunction;
template <typename R, typename... A>
class StaticFunction<R(A...)> final : public FunctionDeclaration<R(A...), true> {
 public:
  using FunctionDeclaration<R(A...), true>::FunctionDeclaration;
  // Calls it on its class's default object.
  [[nodiscard]] R Call(GameThread game_thread,
                       const typename Reflected<A>::Argument&... arguments) const {
    return this->CallOn(game_thread, this->Owner().DefaultObject(), arguments...);
  }

  // Returns the function result (none for a void function) followed by the selected out
  // parameters (zero-based indices).
  template <std::size_t... Outputs>
  [[nodiscard]] auto CallReading(GameThread game_thread,
                                 const typename Reflected<A>::Argument&... arguments) const {
    return this->template CallReadingOn<Outputs...>(game_thread, this->Owner().DefaultObject(),
                                                    arguments...);
  }
};

template <typename Signature>
class MemberFunction;
template <typename R, typename... A>
class MemberFunction<R(A...)> final : public FunctionDeclaration<R(A...), false> {
 public:
  using FunctionDeclaration<R(A...), false>::FunctionDeclaration;
  // Calls it on `self`, an instance of the bound class.
  [[nodiscard]] R Call(GameThread game_thread, Object self,
                       const typename Reflected<A>::Argument&... arguments) const {
    return this->CallOn(game_thread, self, arguments...);
  }

  // Dispatch an interface event through the live receiver's implementation. The declaration
  // stays bound to the native interface and the caller supplies a receiver of the required class.
  [[nodiscard]] Result<R> CallOnReceiver(GameThread game_thread, Object self,
                                         const typename Reflected<A>::Argument&... arguments) const
    requires(!std::is_void_v<R>)
  {
    return this->DispatchOn(game_thread, self, arguments...);
  }

  // On demand, dispatches a parameterless event through the instance's class. Reports whether
  // an override ran. The native declaration stays bound to the base class.
  [[nodiscard]] Result<bool> CallOverride(GameThread game_thread, Object self) const
    requires(std::is_void_v<R> && sizeof...(A) == 0)
  {
    game_thread.Check();
    if (!this->Get() || !this->Owner().Is(self)) return Fail("event or receiver is unavailable");
    const Result<detail::FoundFunction> found =
        detail::FindFunctionOf(ClassOf(self), this->Name(), false);
    if (!found) return std::unexpected(found.error());
    if (found->function == this->Get()) return false;
    if (!found->parameters.empty() || found->return_value.property) {
      return Fail("the event override has an unexpected signature");
    }
    Params params(found->function);
    ue::Call(game_thread, self, params);
    return true;
  }
};

// Implementation.

template <typename T>
Result<void> Field<T>::Find(Struct owner) {
  const std::optional<PropertyInfo> property = FindProperty(owner, Name());
  if (!property) return Fail("no such property");
  const Result<Shape> shape = Reflected<T>::Check(property->field);
  if (!shape) return std::unexpected(shape.error());
  offset_ = static_cast<std::size_t>(property->offset);
  shape_ = *shape;
  SetOutcome(property->field, {});
  return {};
}

namespace detail {

[[nodiscard]] Error ParameterError(std::string_view name, const Error& error);

template <typename R, typename... A>
Result<void> CheckSignature(const FoundFunction& found,
                            const std::array<std::string_view, sizeof...(A)>& names,
                            std::array<Shape, sizeof...(A)>& shapes, Shape& return_shape) {
  if (found.parameters.size() != sizeof...(A)) {
    std::string have;
    for (const Parameter& p : found.parameters) have += (have.empty() ? "" : ", ") + p.name;
    return Fail(std::format("has {} parameters ({}), declared {}", found.parameters.size(), have,
                            sizeof...(A)));
  }

  Result<void> checked;
  std::size_t i = 0;
  [[maybe_unused]] const auto check = [&]<typename P>() {  // unused without parameters
    if (!checked) return;
    const Parameter& p = found.parameters[i];
    if (p.name != names.at(i)) {
      checked = Fail(std::format("parameter {} is {}, declared {}", i + 1, p.name, names.at(i)));
    } else if (const Result<Shape> shape = Reflected<P>::Check(p.property); !shape) {
      checked = std::unexpected(ParameterError(p.name, shape.error()));
    } else {
      shapes.at(i) = *shape;
    }
    ++i;
  };
  (check.template operator()<A>(), ...);
  if (!checked) return checked;

  if constexpr (std::is_void_v<R>) {
    if (found.return_value.property) return Fail("returns a value, declared void");
  } else {
    if (!found.return_value.property) {
      return Fail("returns nothing, declared " + Reflected<R>::Name());
    }
    const Result<Shape> shape = Reflected<R>::Check(found.return_value.property);
    if (!shape) return std::unexpected(ParameterError("the return value", shape.error()));
    return_shape = *shape;
  }
  return {};
}

}  // namespace detail

template <typename R, typename... A, bool Static>
Result<void> FunctionDeclaration<R(A...), Static>::Find(Struct owner) {
  Result<detail::FoundFunction> found = detail::FindFunctionOf(owner, Name(), Static);
  if (!found) return std::unexpected(found.error());
  if (Result<void> checked =
          detail::CheckSignature<R, A...>(*found, names_, shapes_, return_shape_);
      !checked) {
    return checked;
  }
  found_ = std::move(*found);
  SetOutcome(found_.function, {});
  return {};
}

template <typename R, typename... A, bool Static>
Result<memory::Address> FunctionDeclaration<R(A...), Static>::Implementation() const {
  if (!found_.function) return Fail(FullName() + " isn't resolved");
  if constexpr (Static) {
    return FindImplementation(found_.function, FullName());
  } else {
    const Object self = Owner().DefaultObject();
    if (!self) return Fail(FullName() + ": its class has no default object");
    return FindImplementation(found_.function, FullName(), self);
  }
}

template <typename R, typename... A, bool Static>
R FunctionDeclaration<R(A...), Static>::CallOn(
    GameThread game_thread, Object object,
    const typename Reflected<A>::Argument&... arguments) const {
  const auto block = CallBlock(game_thread, object, found_, shapes_, arguments...);
  if constexpr (!std::is_void_v<R>) return ReadReturn(block);
}

template <typename R, typename... A, bool Static>
std::vector<std::byte> FunctionDeclaration<R(A...), Static>::CallBlock(
    GameThread game_thread, Object object, const detail::FoundFunction& found,
    const std::array<Shape, sizeof...(A)>& shapes,
    const typename Reflected<A>::Argument&... arguments) {
  // FString arguments' text, alive until the call returns: the game copies it.
  std::vector<std::u16string> texts;
  texts.reserve(sizeof...(A));

  return detail::CallWith(game_thread, object, found.function, [&](std::span<std::byte> bytes) {
    std::size_t i = 0;
    [[maybe_unused]] const auto encode =
        [&]<typename P>(const typename Reflected<P>::Argument& argument) {
          const std::span<std::byte> to = bytes.subspan(found.parameters[i].offset);
          if constexpr (std::is_same_v<P, FString>) {
            const std::u16string& text = texts.emplace_back(std::u16string(argument) + u'\0');
            const memory::Address data = memory::AddressOf(text.data());
            const auto num = static_cast<int32_t>(text.size());
            std::memcpy(to.data(), &data, sizeof(data));
            std::memcpy(to.subspan(layout::kArrayNum).data(), &num, sizeof(num));
            std::memcpy(to.subspan(layout::kArrayMax).data(), &num, sizeof(num));
          } else {
            Reflected<P>::Encode(to, argument, shapes.at(i));
          }
          ++i;
        };
    (encode.template operator()<A>(arguments), ...);
  });
}

}  // namespace cvap::ue

#endif  // SRC_UE_INCLUDE_UE_DECLARE_H_
