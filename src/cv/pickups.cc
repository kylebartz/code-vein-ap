// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/pickups.h"

#include "cv/modules.h"
#include "ue/declare.h"

namespace cvap::cv {

namespace {

// Made on first use and never destroyed (ue/declare.h).
struct PickupTypes {
  ue::Declarations group{"pickups"};

  // Every item on the ground (Extensions.FieldTriggerItemBase), the observer's start (#7).
  struct FieldTriggerItemBase : ue::Bind {
    explicit FieldTriggerItemBase(ue::Declarations& g) : Bind(g, "FieldTriggerItemBase") {}
    ue::Field<ArmamentDegenerationBuildType> degeneration_type{*this, "DegenerationType"};
  } item{group};
};

PickupTypes& Types() {
  static auto& types = *new PickupTypes;
  return types;
}

}  // namespace

ue::Declarations& PickupDeclarations() { return Types().group; }

}  // namespace cvap::cv
