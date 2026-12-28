// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The two enums of FieldTriggerBase:ProcessInputButtonEvent (research/pickups.md), whose input
// overrides pickups.cc and chests.cc both hook.
#ifndef SRC_CV_INTERNAL_CV_FIELD_TRIGGER_H_
#define SRC_CV_INTERNAL_CV_FIELD_TRIGGER_H_

#include <array>
#include <cstdint>
#include <string_view>

#include "ue/declare.h"

namespace cvap::cv {

enum class FieldTriggerInputType : uint8_t {
  kPressDecide = 0,
  kReleaseDecide = 1,
  kPressCancel = 2,
  kReleaseCancel = 3,
  kForce = 4
};
enum class FieldTriggerBindingState : uint8_t { kUpdate = 0 };

}  // namespace cvap::cv

template <>
struct cvap::ue::GameEnum<cvap::cv::FieldTriggerInputType> {
  using E = cvap::cv::FieldTriggerInputType;
  static constexpr std::string_view kName = "EFieldTriggerInputType";
  static constexpr std::array<EnumValueName<E>, 5> kValues = {{
      {E::kPressDecide, "PressDecide"},
      {E::kReleaseDecide, "ReleaseDecide"},
      {E::kPressCancel, "PressCancel"},
      {E::kReleaseCancel, "ReleaseCancel"},
      {E::kForce, "Force"},
  }};
};

template <>
struct cvap::ue::GameEnum<cvap::cv::FieldTriggerBindingState> {
  using E = cvap::cv::FieldTriggerBindingState;
  static constexpr std::string_view kName = "EFieldTriggerBindingState";
  static constexpr std::array<EnumValueName<E>, 1> kValues = {{{E::kUpdate, "Update"}}};
};

#endif  // SRC_CV_INTERNAL_CV_FIELD_TRIGGER_H_
