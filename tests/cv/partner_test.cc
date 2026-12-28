// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/partner.h"

#include <cstdint>

#include "doctest/doctest.h"

namespace cvap::cv {
namespace {

// The expectations come from the decompiled scenes (research/story-order.md, "Partner"):
// BP_ScenarioFlowDiagram_e01300 calls SetBuddy(6) after its scene, and on the playback-failure
// path without writing e01300; e01700 and e01806 call SetBuddy(0) at Start, before their scene
// writes its symbol, which a failed playback skips; e02000_e02100 writes e02100 with the transfer
// to Home Base. 255 is the menu's "no partner".
constexpr uint8_t kLouis = 0;
constexpr uint8_t kYakumo = 1;
constexpr uint8_t kOliver = 6;

TEST_CASE("no partner is none, whatever the story") {
  CHECK_EQ(ClassifyPartner(255, false), PartnerRole::kNone);
  CHECK_EQ(ClassifyPartner(255, true), PartnerRole::kNone);
}

TEST_CASE("Oliver is always the story's, also after the lane") {
  CHECK_EQ(ClassifyPartner(kOliver, false), PartnerRole::kStory);
  // A flag-only jump left Oliver an ally after his release (research/progress-flags.md).
  CHECK_EQ(ClassifyPartner(kOliver, true), PartnerRole::kStory);
}

TEST_CASE("Louis is the story's until e02100") {
  // SetBuddy(0) runs at e01700's and e01806's Start, before their symbol; a failed playback skips
  // it, so only e02100 tells.
  CHECK_EQ(ClassifyPartner(kLouis, false), PartnerRole::kStory);
  CHECK_EQ(ClassifyPartner(kLouis, true), PartnerRole::kChosen);
}

TEST_CASE("any other partner is chosen") {
  CHECK_EQ(ClassifyPartner(kYakumo, false), PartnerRole::kChosen);
  CHECK_EQ(ClassifyPartner(kYakumo, true), PartnerRole::kChosen);
}

}  // namespace
}  // namespace cvap::cv
