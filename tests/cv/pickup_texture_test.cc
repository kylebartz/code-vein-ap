// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/pickup_texture.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "doctest/doctest.h"

#include "base/error.h"
#include "base/memory.h"
#include "cv/fake_game_thread.h"
#include "support/fake_host.h"
#include "support/fake_memory.h"
#include "ue/declare.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap {
namespace {

using memory::Address;
using test::FakeEngine;

// EPropertyFlags CPF_Parm | CPF_OutParm | CPF_ReturnParm and FUNC_Native (UE 4.18).
constexpr uint64_t kReturn = 0x580;
constexpr uint32_t kNative = 0x400;
// UObject::ProcessEvent's vtable slot in the fake (as in fake_display_item.h).
constexpr Address kProcessEvent = 0x1F8;

// What tools/pickup_texture.py writes (research/native-ui.md, "A texture package"), and the
// asset path its pak mounts it at (../../../CodeVein/Content/ + CodeVeinAP/T_Archipelago).
constexpr std::string_view kPackage = "/Game/CodeVeinAP/T_Archipelago";
constexpr std::string_view kAsset = "CodeVein/Content/CodeVeinAP/T_Archipelago";

struct Fixture;
Fixture* active = nullptr;

// The Steam SDK's Texture2D with its two reflected size getters, a package holding one texture,
// and a lookup that records what it was asked for.
struct Fixture {
  test::FakeMemory memory;
  FakeEngine engine{memory};
  Address thunk = memory.Allocate(16);
  Address vtable = memory.Allocate(0x200);
  Address texture_class = engine.MakeClass("Texture2D", engine.ObjectClass(), 0x110);
  Address width_fn = Getter("Blueprint_GetSizeX");
  Address height_fn = Getter("Blueprint_GetSizeY");
  Address package = engine.AddObject(kPackage, engine.PackageClass());
  Address texture = Texture("T_Archipelago", texture_class, package);
  Address returned = texture;
  int32_t width = 512, height = 512;
  std::vector<std::string> lookups;
  std::vector<Address> size_reads;
  bool fail_lookup = false;
  Address expire_after = 0;  // the getter after which the texture is no longer loaded

  Fixture() {
    active = this;
    ue::SetGlobals(engine.Globals());
    memory.Write(vtable + kProcessEvent, &ProcessEvent);
  }
  ~Fixture() { active = nullptr; }
  Fixture(const Fixture&) = delete;
  Fixture& operator=(const Fixture&) = delete;
  Fixture(Fixture&&) = delete;
  Fixture& operator=(Fixture&&) = delete;

  // A native const member function returning an int32 (Steam SDK Texture2D).
  Address Getter(std::string_view name) {
    const Address function = engine.AddFunction(texture_class, name, kNative, 4, 0, thunk);
    engine.AddProperty(function, "ReturnValue", engine.PropertyClass("IntProperty"), 0, 4, kReturn);
    return function;
  }

  Address Texture(std::string_view name, Address cls, Address outer) {
    const Address object = engine.AddObject(name, cls, outer);
    memory.Write(object, vtable);
    return object;
  }

  static void ProcessEvent(Address receiver, Address function, void* params) {
    REQUIRE((function == active->width_fn || function == active->height_fn));
    active->size_reads.push_back(receiver);
    const int32_t value = function == active->width_fn ? active->width : active->height;
    std::memcpy(params, &value, sizeof(value));
    if (function == active->expire_after) {
      active->memory.Write<int32_t>(receiver + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
    }
  }

  static void Resolve(ue::GameThread thread) {
    std::array groups{&cv::PickupTextureDeclarations()};
    REQUIRE(ue::Resolve(thread, groups).errors.empty());
  }

  [[nodiscard]] cv::AssetLookup Lookup() {
    return [this](ue::GameThread, std::string_view asset) {
      lookups.emplace_back(asset);
      if (fail_lookup) return Result<ue::Object>(Fail("simulated lookup failure"));
      return Result<ue::Object>(ue::Object(returned));
    };
  }

  [[nodiscard]] Result<cv::PickupTextureStatus> Check(ue::GameThread thread) {
    Resolve(thread);
    return cv::CheckPickupTexture(thread, Lookup());
  }

  [[nodiscard]] Address Select(ue::GameThread thread, cv::PickupTextureMemory& selection) {
    Resolve(thread);
    return cv::SelectPickupTexture(thread, selection, Lookup()).Address();
  }
};

TEST_CASE("pickup texture check accepts only the package's own 512 square Texture2D") {
  Fixture f;
  std::string error;
  std::size_t reads = 2;
  SUBCASE("the written texture") { error = ""; }
  SUBCASE("another object name") {
    f.returned = f.Texture("T_Other", f.texture_class, f.package);
    error = "unexpected pickup texture name";
    reads = 0;
  }
  SUBCASE("a derived class") {
    const Address derived = f.engine.MakeClass("LightMapTexture2D", f.texture_class, 0x110);
    f.returned = f.Texture("T_Archipelago", derived, f.package);
    error = "the pickup texture is not a live Texture2D";
    reads = 0;
  }
  SUBCASE("a class default object") {
    f.memory.Write<int32_t>(f.texture + FakeEngine::kObjectFlags,
                            FakeEngine::kRfClassDefaultObject);
    error = "the pickup texture is not a live Texture2D";
    reads = 0;
  }
  SUBCASE("an object still loading") {
    f.memory.Write<int32_t>(f.texture + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
    error = "the pickup texture is not a live Texture2D";
    reads = 0;
  }
  SUBCASE("a package of another name") {
    const Address other = f.engine.AddObject("/Game/UserInterface/Icons", f.engine.PackageClass());
    f.returned = f.Texture("T_Archipelago", f.texture_class, other);
    error = "the pickup texture is not in its own package";
    reads = 0;
  }
  SUBCASE("an outer that is not a package") {
    const Address owner = f.Texture(kPackage, f.texture_class, f.package);
    f.returned = f.Texture("T_Archipelago", f.texture_class, owner);
    error = "the pickup texture is not in its own package";
    reads = 0;
  }
  SUBCASE("a top-level outer of another class") {
    const Address owner = f.engine.AddObject(kPackage, f.engine.ObjectClass());
    f.returned = f.Texture("T_Archipelago", f.texture_class, owner);
    error = "the pickup texture is not in its own package";
    reads = 0;
  }
  SUBCASE("a nested package") {
    const Address outer = f.engine.AddObject("Outer", f.engine.PackageClass());
    const Address nested = f.engine.AddObject(kPackage, f.engine.PackageClass(), outer);
    f.returned = f.Texture("T_Archipelago", f.texture_class, nested);
    error = "the pickup texture is not in its own package";
    reads = 0;
  }
  SUBCASE("another size") {
    f.height = 256;
    error = "the pickup texture is 512x256, expected 512x512";
  }
  SUBCASE("no platform data") {
    f.width = 0;
    f.height = 0;
    error = "the pickup texture is 0x0, expected 512x512";
  }
  SUBCASE("expired while its width was read") {
    f.expire_after = f.width_fn;
    error = "the pickup texture expired during the check";
    reads = 1;
  }
  SUBCASE("expired while its height was read") {
    f.expire_after = f.height_fn;
    error = "the pickup texture expired during the check";
  }

  const auto before = memory::Read<std::array<uint8_t, 0x110>>(f.texture);
  test::OnGameThread([&](ue::GameThread thread) {
    const auto status = f.Check(thread);

    CHECK_EQ(f.lookups, std::vector<std::string>{std::string(kAsset)});
    if (error.empty()) {
      REQUIRE(status);
      CHECK(status->found);
      CHECK_EQ(status->width, 512);
      CHECK_EQ(status->height, 512);
      CHECK_GE(status->lookup.count(), 0);
    } else {
      REQUIRE_FALSE(status);
      CHECK_EQ(status.error().message, error);
    }
    CHECK_EQ(f.size_reads, std::vector<Address>(reads, f.returned));
    if (f.expire_after == 0) {
      CHECK(memory::Read<std::array<uint8_t, 0x110>>(f.texture) == before);
    }
  });
}

TEST_CASE("pickup texture check reports a missing package without reading anything") {
  Fixture f;
  f.returned = 0;

  test::OnGameThread([&](ue::GameThread thread) {
    const auto status = f.Check(thread);

    REQUIRE(status);
    CHECK_FALSE(status->found);
    CHECK_EQ(status->width, 0);
    CHECK_EQ(f.lookups.size(), 1);
    CHECK(f.size_reads.empty());
  });
}

TEST_CASE("pickup texture check passes a failed lookup on once") {
  Fixture f;
  f.fail_lookup = true;

  test::OnGameThread([&](ue::GameThread thread) {
    const auto status = f.Check(thread);

    REQUIRE_FALSE(status);
    CHECK_EQ(status.error().message, "simulated lookup failure");
    CHECK_EQ(f.lookups.size(), 1);
    CHECK(f.size_reads.empty());
  });
}

TEST_CASE("pickup texture selection returns the checked texture and looks it up for every row") {
  Fixture f;
  test::UseFakeHost();
  cv::PickupTextureMemory memory;

  test::OnGameThread([&](ue::GameThread thread) {
    CHECK_EQ(f.Select(thread, memory), f.texture);
    CHECK_EQ(f.Select(thread, memory), f.texture);

    CHECK_EQ(f.lookups, std::vector<std::string>(2, std::string(kAsset)));
    CHECK_EQ(f.size_reads.size(), 4);
    CHECK_FALSE(memory.unavailable);
    CHECK(test::Logged().empty());
  });
}

TEST_CASE("pickup texture selection remembers a lasting fallback and reports it once") {
  Fixture f;
  test::UseFakeHost();
  cv::PickupTextureMemory memory;
  std::string reason;
  SUBCASE("no package") {
    f.returned = 0;
    reason = "not found";
  }
  SUBCASE("a failed lookup") {
    f.fail_lookup = true;
    reason = "simulated lookup failure";
  }
  SUBCASE("another object") {
    f.returned = f.Texture("T_Other", f.texture_class, f.package);
    reason = "unexpected pickup texture name";
  }
  SUBCASE("another size") {
    f.width = 0;
    reason = "the pickup texture is 0x512, expected 512x512";
  }

  test::OnGameThread([&](ue::GameThread thread) {
    CHECK_EQ(f.Select(thread, memory), 0);
    CHECK_EQ(f.Select(thread, memory), 0);

    CHECK_EQ(f.lookups.size(), 1);
    CHECK(memory.unavailable);
    CHECK_EQ(test::Logged(), std::vector<std::string>{"info: pickup texture: " + reason +
                                                      "; label rows use Chemical Light's icon"});
  });
}

TEST_CASE("pickup texture selection falls back for one row when the texture expires in a getter") {
  Fixture f;
  test::UseFakeHost();
  cv::PickupTextureMemory memory;
  std::size_t reads = 0;
  SUBCASE("width") {
    f.expire_after = f.width_fn;
    reads = 1;
  }
  SUBCASE("height") {
    f.expire_after = f.height_fn;
    reads = 2;
  }

  test::OnGameThread([&](ue::GameThread thread) {
    CHECK_EQ(f.Select(thread, memory), 0);
    CHECK_EQ(f.size_reads.size(), reads);
    CHECK_FALSE(memory.unavailable);

    // The next row looks the texture up again, and a second expiry is not reported again.
    f.memory.Write<int32_t>(f.texture + FakeEngine::kObjectFlags, 0);
    CHECK_EQ(f.Select(thread, memory), 0);
    f.expire_after = 0;
    f.memory.Write<int32_t>(f.texture + FakeEngine::kObjectFlags, 0);
    CHECK_EQ(f.Select(thread, memory), f.texture);

    CHECK_EQ(f.lookups.size(), 3);
    CHECK_EQ(test::Logged(),
             std::vector<std::string>{"info: pickup texture: the pickup texture expired during "
                                      "the check; label rows use Chemical Light's icon"});
  });
}
}  // namespace
}  // namespace cvap
