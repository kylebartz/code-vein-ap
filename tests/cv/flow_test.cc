// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/flow.h"

#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "doctest/doctest.h"

namespace cvap {

namespace {

using cv::CopyAction;
using cv::FlowChange;
using cv::FlowWatch;

// The states and transitions as the game named them in the live game (research/engine.md, "The
// progress flags: setters and loads").
constexpr std::string_view kLoad = "ToFieldAsHost_FromTitle_ViaDecidedSavedataToLoad";
constexpr std::string_view kQuit = "ToTitle_FromFieldAsHost_ViaQuitGameNormaly";

std::string_view CopyName(CopyAction copy) {
  switch (copy) {
    case CopyAction::kKeep:
      return "keep";
    case CopyAction::kDrop:
      return "drop";
    case CopyAction::kRetake:
      return "retake";
    case CopyAction::kCompare:
      return "compare";
  }
  return "?";
}

struct EventName {
  std::string operator()(const cv::SaveLoaded& loaded) const {
    return " SaveLoaded{" + loaded.via + "}";
  }
  std::string operator()(const cv::SaveUnloaded& unloaded) const {
    return " SaveUnloaded{" + unloaded.via + "}";
  }
  std::string operator()(const cv::NewGameSaved& /*saved*/) const { return " NewGameSaved"; }
  std::string operator()(const cv::NewGame& /*new_game*/) const { return " NewGame"; }
};

// A change in one line: "<state> <copy> via=<transition>", then its event if any; or "nothing".
std::string Describe(const std::optional<FlowChange>& change) {
  if (!change) return "nothing";
  std::string text =
      change->state + " " + std::string(CopyName(change->copy)) + " via=" + change->via;
  if (change->event) text += std::visit(EventName{}, *change->event);
  return text;
}

std::string See(FlowWatch& watch, std::string_view state, std::string_view transition = "") {
  return Describe(watch.See(state, transition));
}

// What entering the world through a load says.
std::string Loaded() {
  return "FieldAsHost retake via=" + std::string(kLoad) + " SaveLoaded{" + std::string(kLoad) + "}";
}

}  // namespace

TEST_CASE("a load: Title, None through the transition, then FieldAsHost") {
  FlowWatch watch;
  CHECK_EQ(See(watch, "Title"), "Title drop via=");
  CHECK(watch.AtTitle());
  CHECK_EQ(See(watch, "Title", kLoad), "nothing");
  CHECK_FALSE(watch.AtTitle());
  CHECK_EQ(See(watch, "None", kLoad), "nothing");
  CHECK_FALSE(watch.InField());

  CHECK_EQ(See(watch, "FieldAsHost"), Loaded());
  CHECK(watch.InField());
  CHECK_EQ(See(watch, "FieldAsHost"), "nothing");  // the same reading again
}

TEST_CASE("the return to the title unloads the save and drops the copy") {
  FlowWatch watch;
  CHECK_EQ(See(watch, "Title"), "Title drop via=");
  CHECK_EQ(See(watch, "None", kLoad), "nothing");
  CHECK_EQ(See(watch, "FieldAsHost"), Loaded());

  CHECK_EQ(See(watch, "FieldAsHost", kQuit), "nothing");
  CHECK_FALSE(watch.InField());  // the table isn't compared during the transition
  CHECK_EQ(See(watch, "None", kQuit), "nothing");
  CHECK_EQ(See(watch, "Title"),
           "Title drop via=" + std::string(kQuit) + " SaveUnloaded{" + std::string(kQuit) + "}");
}

TEST_CASE("a new game: character creation drops the copy, its world takes it without a load") {
  FlowWatch watch;
  CHECK_EQ(See(watch, "Title"), "Title drop via=");
  CHECK_EQ(See(watch, "None", "ToAvatarCreation"), "nothing");
  CHECK_EQ(See(watch, "AvatarCreation"), "AvatarCreation drop via=ToAvatarCreation NewGame");

  CHECK_EQ(See(watch, "None", "ToFieldAsHost"), "nothing");
  CHECK_EQ(See(watch, "FieldAsHost"), "FieldAsHost retake via=ToFieldAsHost");
}

TEST_CASE(
    "only settled avatar creation through StartGameWithNewlySavedata confirms the save gate") {
  FlowWatch creation;
  CHECK_EQ(See(creation, "AvatarCreation"), "AvatarCreation drop via= NewGame");
  CHECK_FALSE(creation.See("None", "CreationTransition", "StartGameWithNewlySavedata"));
  CHECK_EQ(See(creation, "FieldAsHost"), "FieldAsHost retake via=CreationTransition NewGameSaved");

  FlowWatch other_event;
  CHECK(other_event.See("AvatarCreation", ""));
  CHECK_FALSE(other_event.See("None", "StartGameWithNewlySavedata", "OtherEvent"));
  CHECK_EQ(See(other_event, "FieldAsHost"), "FieldAsHost retake via=StartGameWithNewlySavedata");

  FlowWatch reload;
  CHECK_EQ(See(reload, "FieldAsHost"), "FieldAsHost retake via=");
}

TEST_CASE("a transition back into the world compares the table, with no event") {
  FlowWatch watch;
  CHECK_EQ(See(watch, "Title"), "Title drop via=");
  CHECK_EQ(See(watch, "None", kLoad), "nothing");
  CHECK_EQ(See(watch, "FieldAsHost"), Loaded());

  CHECK_EQ(See(watch, "FieldAsHost", "ToFieldAsHost_ViaTravel"), "nothing");
  CHECK_EQ(See(watch, "FieldAsHost"), "FieldAsHost compare via=ToFieldAsHost_ViaTravel");
  CHECK(watch.InField());
}

TEST_CASE("a hot reload in the world takes the copy without a load") {
  FlowWatch watch;
  CHECK_EQ(See(watch, "FieldAsHost"), "FieldAsHost retake via=");
  CHECK(watch.InField());
}

TEST_CASE("the first tick at Continue comes during the load: the world entered is a load") {
  FlowWatch watch;
  CHECK_EQ(See(watch, "None", kLoad), "nothing");
  CHECK_EQ(See(watch, "FieldAsHost"), Loaded());
}

TEST_CASE("only the native saved-data transition verifies a load from the title") {
  const auto from_title = [](const std::optional<FlowChange>& change) -> std::optional<bool> {
    if (!change || !change->event) return std::nullopt;
    const auto* loaded = std::get_if<cv::SaveLoaded>(&*change->event);
    return loaded != nullptr ? std::optional(loaded->from_title) : std::nullopt;
  };

  FlowWatch observed;
  CHECK(observed.See("Title", ""));
  CHECK_FALSE(observed.See("None", kLoad));
  CHECK_EQ(from_title(observed.See("FieldAsHost", "")), true);

  FlowWatch reloaded;
  CHECK_FALSE(reloaded.See("None", kLoad));
  CHECK_EQ(from_title(reloaded.See("FieldAsHost", "")), true);

  FlowWatch other_transition;
  CHECK(other_transition.See("Title", ""));
  CHECK_FALSE(other_transition.See("None", "ToFieldAsHost"));
  CHECK_EQ(from_title(other_transition.See("FieldAsHost", "")), false);
}

}  // namespace cvap
