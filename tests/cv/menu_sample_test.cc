// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Stock menu layouts and getter signatures from the Steam 1.53.93354 SDK
// (research/connection-ui.md, "Stock keyboard evidence"). Synthetic UObject field offsets.
#include "cv/menu_sample.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "doctest/doctest.h"

#include "base/memory.h"
#include "cv/cv.h"
#include "cv/fake_game_thread.h"
#include "support/fake_memory.h"
#include "ue/declare.h"
#include "ue/fake_engine.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::test {

void WithOfflineSession(void (*run)(FakeEngine&));

namespace {

using memory::Address;
using Selection = cv::MenuSample::Selection;
using State = cv::MenuReading::State;

struct Replies {
  int field_name = 0, status_name = 0;
  Address manager = 0, field = 0, status = 0, selected = 0;
  int selection_reads = 0;
  std::array<bool, 7> flags = {true, true, true, true, false, false, false};
};
Replies replies;

constexpr std::array<std::string_view, 7> kFlags = {
    "IsActive",      "IsMenuOpen",    "IsMenuVisible",  "IsTopMenu",
    "IsMenuOpening", "IsMenuClosing", "IsMenuReturning"};

void MenuEvent(Address receiver, Address function, void* params) {
  const auto name = ue::ObjectName(ue::Object(function));
  if (name == "Conv_StringToName") {
    auto bytes = std::span(static_cast<std::byte*>(params), 24);
    int length = 0;
    std::memcpy(&length, bytes.subspan(8).data(), 4);
    const int index = length == 10 ? replies.field_name : replies.status_name;
    std::memcpy(bytes.subspan(16).data(), &index, 4);
    return;
  }
  if (name == "GetUIManager" || name == "GetMenu") {
    auto bytes = std::span(static_cast<std::byte*>(params), 16);
    int index = 0;
    std::memcpy(&index, bytes.data(), 4);
    Address result = replies.manager;
    if (name == "GetMenu") result = index == replies.field_name ? replies.field : replies.status;
    std::memcpy(bytes.subspan(8).data(), &result, 8);
    return;
  }
  if (name == "GetSelectedMenuPiece") {
    ++replies.selection_reads;
    CHECK_EQ(receiver, replies.field);
    std::memcpy(params, &replies.selected, 8);
    return;
  }
  for (std::size_t i = 0; i < kFlags.size(); ++i) {
    if (name == kFlags.at(i)) {
      const bool flag = receiver == replies.field ? replies.flags.at(i) : !replies.flags.at(i);
      std::memcpy(params, &flag, 1);
      return;
    }
  }
  FAIL("unexpected UI call");
}

Address FieldTree() { return memory::Read<Address>(replies.field + 0x28); }

struct Menus {
  FakeEngine* fake;
  FakeMemory* memory = &fake->Memory();
  Address vtable = memory->Allocate(std::size_t{0x40} * 8);
  Address object = fake->PropertyClass("ObjectProperty");
  Address boolean = fake->PropertyClass("BoolProperty");
  Address name = fake->PropertyClass("NameProperty");
  Address widget = Class("Widget");
  Address user = Class("UserWidget", widget);
  Address menu = Class("MenuBase", user);
  Address piece = Class("MenuPieceBase", user);
  Address item = Class("WDT_FieldMenuMainItem_C", piece);
  Address tree_type = Class("WidgetTree");

  explicit Menus(FakeEngine& engine) : fake(&engine) {
    replies = {};
    // ProcessEvent occupies slot 0x3F on Steam (research/engine.md).
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- fake ProcessEvent vtable slot
    memory->Write(vtable + (Address{0x3F} * 8), reinterpret_cast<Address>(&MenuEvent));
    AddQueries();
    AddOtherDeclarations();
    replies.field = Owner("WDT_FieldMenu_C");
    replies.status = Owner("WDT_StatusMenuPage_C");
    replies.selected = fake->AddObject("FieldMenu02_Status", item, FieldTree());
    OnGameThread([](ue::GameThread thread) {
      const auto resolution = ue::Resolve(thread, cv::Declarations());
      for (const auto& error : resolution.errors) {
        if (error.message.starts_with("names:") || error.message.starts_with("title:") ||
            error.message.starts_with("connection panel:")) {
          FAIL(error.message);
        }
      }
    });
  }

  [[nodiscard]] Address Class(std::string_view type, Address parent = 0) const {
    return fake->MakeClass(type, parent == 0 ? fake->ObjectClass() : parent, 0x90);
  }

  [[nodiscard]] Address Owner(std::string_view type) const {
    const Address owner = fake->AddObject("Menu", Class(type, menu));
    memory->Write(owner, vtable);
    memory->Write(owner + 0x28, fake->AddObject("Tree", tree_type, owner));
    return owner;
  }

  [[nodiscard]] Address Static(std::string_view type) const {
    const auto cls = Class(type);
    memory->Write(fake->AddObject("Default", cls, 0, FakeEngine::kRfClassDefaultObject), vtable);
    return cls;
  }

  [[nodiscard]] Address Property(Address owner, std::string_view key, Address type, int offset,
                                 int size, uint64_t flags = 0) const {
    const auto prop = fake->AddProperty(owner, key, type, offset, size, flags);
    if (type == boolean) memory->Write<uint8_t>(prop + FakeEngine::kBoolFieldMask, 0xFF);
    return prop;
  }

  void Function(Address cls, std::string_view method, Address result, int size,
                std::string_view argument = {}, Address type = 0, int width = 0,
                bool is_static = false) const {
    const auto fn = fake->AddFunction(cls, method, is_static ? 0x2400 : 0x400,
                                      static_cast<uint16_t>(size + width),
                                      result != 0 ? static_cast<uint16_t>(width) : 0xFFFF, 0);
    if (type != 0) (void)Property(fn, argument, type, 0, width, 0x80);
    if (result != 0) (void)Property(fn, "ReturnValue", result, width, size, 0x480);
  }

  void AddQueries() const {
    replies.field_name = fake->Name("FieldMenu");
    replies.status_name = fake->Name("Status");
    Function(Static("KismetStringLibrary"), "Conv_StringToName", name, 8, "inString",
             fake->PropertyClass("StrProperty"), 16, true);
    Function(Static("KismetTextLibrary"), "Conv_StringToText", fake->PropertyClass("TextProperty"),
             24, "inString", fake->PropertyClass("StrProperty"), 16, true);
    Function(Static("UIHelper"), "GetUIManager", object, 8, "WorldContextObject", object, 8, true);
    const auto manager = Class("UIManagerComponent");
    Function(manager, "GetMenu", object, 8, "TargetMenuName", name, 8);
    replies.manager = fake->AddObject("Manager", manager);
    memory->Write(replies.manager, vtable);
    (void)Property(user, "WidgetTree", object, 0x28, 8);
    (void)Property(tree_type, "RootWidget", object, 0x28, 8);
    for (const auto flag : kFlags) Function(menu, flag, boolean, 1);
    Function(menu, "GetSelectedMenuPiece", object, 8);
  }

  void AddOtherDeclarations() const;
};

// The shared title and panel groups must resolve in full. These methods must never run.
void Menus::AddOtherDeclarations() const {
  const Address integer = fake->PropertyClass("IntProperty");
  Function(widget, "RemoveFromParent", 0, 0);
  Function(widget, "ForceLayoutPrepass", 0, 0);
  const Address panel = Class("PanelWidget", widget);
  Function(panel, "GetChildrenCount", integer, 4);
  Function(panel, "GetChildAt", object, 8, "Index", integer, 4);
  Function(panel, "AddChild", object, 8, "Content", object, 8);
  Function(Class("CanvasPanel", panel), "AddChildToCanvas", object, 8, "Content", object, 8);
  const auto slot = Class("CanvasPanelSlot");
  Function(slot, "SetAutoSize", 0, 0, "InbAutoSize", boolean, 1);
  const auto label = Class("TextBlock", widget);
  Function(label, "SetText", 0, 0, "InText", fake->PropertyClass("TextProperty"), 24);
  const auto spawn = fake->AddFunction(Static("GameplayStatics"), "SpawnObject", 0x2400, 24, 16, 0);
  (void)Property(spawn, "ObjectClass", fake->PropertyClass("ClassProperty"), 0, 8, 0x80);
  (void)Property(spawn, "Outer", object, 8, 8, 0x80);
  (void)Property(spawn, "ReturnValue", object, 16, 8, 0x480);

  const auto structure = fake->PropertyClass("StructProperty");
  const auto setter = [&](Address cls, std::string_view method, std::string_view argument,
                          std::string_view type, uint16_t size) {
    const auto fn = fake->AddFunction(cls, method, 0x400, size, 0xFFFF, 0);
    const auto prop = Property(fn, argument, structure, 0, size, 0x80);
    const auto data = fake->MakeStruct(type, size);
    memory->Write(prop + FakeEngine::kPropertyInner, data);
    return data;
  };
  setter(slot, "SetLayout", "InLayoutData", "AnchorData", 40);
  const auto border = Class("Border", widget);
  setter(border, "SetPadding", "InPadding", "Margin", 16);
  setter(border, "SetBrushColor", "InBrushColor", "LinearColor", 16);
  memory->Write(Property(label, "Font", structure, 0x28, 8) + FakeEngine::kPropertyInner,
                setter(label, "SetFont", "InFontInfo", "SlateFontInfo", 8));
  memory->Write(Property(label, "ColorAndOpacity", structure, 0x30, 8) + FakeEngine::kPropertyInner,
                setter(label, "SetColorAndOpacity", "InColorAndOpacity", "SlateColor", 8));

  const auto layout = Static("WidgetLayoutLibrary");
  Function(layout, "GetViewportScale", fake->PropertyClass("FloatProperty"), 4,
           "WorldContextObject", object, 8, true);
  const auto viewport = fake->AddFunction(layout, "GetViewportSize", 0x2400, 16, 8, 0);
  (void)Property(viewport, "WorldContextObject", object, 0, 8, 0x80);
  const auto size = fake->AddFunction(widget, "GetDesiredSize", 0x400, 8, 0, 0);
  const auto vector = fake->MakeStruct("Vector2D", 8);
  memory->Write(
      Property(viewport, "ReturnValue", structure, 8, 8, 0x480) + FakeEngine::kPropertyInner,
      vector);
  memory->Write(Property(size, "ReturnValue", structure, 0, 8, 0x480) + FakeEngine::kPropertyInner,
                vector);
  const auto visibility = fake->AddFunction(widget, "SetVisibility", 0x400, 1, 0xFFFF, 0);
  const auto value =
      Property(visibility, "InVisibility", fake->PropertyClass("ByteProperty"), 0, 1, 0x80);
  constexpr std::array<std::pair<std::string_view, int64_t>, 2> kStates = {
      {{"ESlateVisibility::Hidden", 2}, {"ESlateVisibility::HitTestInvisible", 3}}};
  memory->Write(value + FakeEngine::kPropertyInner, fake->MakeEnum("ESlateVisibility", kStates));
}

cv::MenuSample Sample() {
  cv::MenuSample result;
  OnGameThread([&](ue::GameThread thread) {
    const auto sample = cv::ReadMenuSample(thread);
    if (!sample) FAIL(sample.error().message);
    result = *sample;
  });
  return result;
}

TEST_CASE("menu sample reads separate owners and only a settled field selection") {
  WithOfflineSession([](FakeEngine& fake) {
    const Menus menus(fake);
    const auto sample = Sample();
    CHECK_EQ(sample.field.state, State::kPresent);
    CHECK_EQ(sample.status.state, State::kPresent);
    CHECK_EQ(sample.selection, Selection::kStatus);
    CHECK_EQ(replies.selection_reads, 1);
    for (std::size_t i = 0; i < kFlags.size(); ++i) {
      replies.flags.at(i) = !replies.flags.at(i);
      const auto changed = Sample();
      const auto& field = changed.field;
      const auto& status = changed.status;
      const std::array flags{field.active,  field.open,    field.visible,  field.top,
                             field.opening, field.closing, field.returning};
      const std::array child{status.active,  status.open,    status.visible,  status.top,
                             status.opening, status.closing, status.returning};
      CHECK_EQ(flags, replies.flags);
      for (std::size_t j = 0; j < flags.size(); ++j) CHECK_NE(child.at(j), flags.at(j));
      CHECK_EQ(changed.selection, Selection::kNotRead);
      CHECK_EQ(replies.selection_reads, 1);
      replies.flags.at(i) = !replies.flags.at(i);
    }
  });
}

TEST_CASE("menu sample distinguishes absence from stale or foreign owners and resolves anew") {
  WithOfflineSession([](FakeEngine& fake) {
    const Menus menus(fake);
    const auto field = replies.field;
    replies.field = 0;
    CHECK_EQ(Sample().field.state, State::kAbsent);
    replies.field = replies.status;
    CHECK_EQ(Sample().field.state, State::kUnreadable);
    replies.field = field;
    replies.status = 0;
    CHECK_EQ(Sample().status.state, State::kAbsent);
    fake.Memory().Write(field + FakeEngine::kObjectFlags, FakeEngine::kRfNeedLoad);
    CHECK_EQ(Sample().field.state, State::kUnreadable);
    replies.field = menus.Owner("WDT_FieldMenu_C");
    const auto sample = Sample();
    CHECK_EQ(sample.field.state, State::kPresent);
    CHECK_EQ(sample.selection, Selection::kUnreadable);
    replies.manager = 0;
    OnGameThread([](ue::GameThread thread) {
      const auto missing = cv::ReadMenuSample(thread);
      REQUIRE_FALSE(missing);
      CHECK_EQ(missing.error().message, "menu manager unavailable");
    });
  });
}

TEST_CASE("menu sample never labels an unrelated selection as Status or Exit") {
  WithOfflineSession([](FakeEngine& fake) {
    const Menus menus(fake);
    replies.selected = fake.AddObject("FieldMenu02_07", menus.item, FieldTree());
    CHECK_EQ(Sample().selection, Selection::kExit);
    replies.selected = fake.AddObject("Private", menus.item, FieldTree());
    CHECK_EQ(Sample().selection, Selection::kOther);
    replies.selected = fake.AddObject("FieldMenu02_Status", menus.piece, FieldTree());
    CHECK_EQ(Sample().selection, Selection::kOther);
    replies.selected = fake.AddObject("FieldMenu02_Status", menus.item, FieldTree(), 0,
                                      FakeEngine::kIfPendingKill);
    CHECK_EQ(Sample().selection, Selection::kUnreadable);
    replies.selected = 0;
    CHECK_EQ(Sample().selection, Selection::kNone);
  });
}

TEST_CASE("menu sample refuses unavailable lookup sources even when both menus are absent") {
  WithOfflineSession([](FakeEngine& fake) {
    const Menus menus(fake);
    replies.field = 0;
    replies.status = 0;
    SUBCASE("wrong manager class") { replies.manager = fake.AddObject("Other", menus.menu); }
    SUBCASE("failed name conversion") { replies.field_name = 0; }
    SUBCASE("stale static receiver") {
      std::string_view group_name;
      SUBCASE("name conversion") { group_name = "names"; }
      SUBCASE("UI helper") { group_name = "title"; }
      SUBCASE("network mode") { group_name = "online"; }
      SUBCASE("session") { group_name = "session"; }
      for (const auto* group : cv::Declarations()) {
        if (group->Name() != group_name) continue;
        for (const auto* type : group->Binds()) {
          if (const auto receiver = type->DefaultObject()) {
            fake.Memory().Write(receiver.Address() + FakeEngine::kObjectFlags,
                                FakeEngine::kRfNeedLoad);
          }
        }
      }
    }
    OnGameThread([](ue::GameThread thread) {
      const auto failed = cv::ReadMenuSample(thread);
      REQUIRE_FALSE(failed);
      if (!replies.field_name) CHECK_EQ(failed.error().message, "menu names unavailable");
    });
  });
}

TEST_CASE("menu sample rejects a widget tree from another owner before reading selection") {
  WithOfflineSession([](FakeEngine& fake) {
    const Menus menus(fake);
    fake.Memory().Write(FieldTree() + FakeEngine::kObjectOuter, replies.status);
    const auto sample = Sample();
    CHECK_EQ(sample.field.state, State::kUnreadable);
    CHECK_EQ(sample.status.state, State::kPresent);
    CHECK_EQ(replies.selection_reads, 0);
  });
}

}  // namespace
}  // namespace cvap::test
