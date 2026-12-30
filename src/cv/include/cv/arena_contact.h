// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// A sweep by the local capsule against the gate's brush (research/bosses.md, E).
#ifndef SRC_CV_INCLUDE_CV_ARENA_CONTACT_H_
#define SRC_CV_INCLUDE_CV_ARENA_CONTACT_H_

#include "cv/approach.h"

namespace cvap::cv {

struct ArenaSweep {
  bool moved = false;
  bool blocking = false;
  bool penetrating = false;
  float time = 0;
  Vector normal;
  Vector impact_normal;
  Vector from;
  Vector to;
  Vector input;
  Vector acceleration;
  Vector center;
};

// Only the first hit of an attempt counts. Pressure and key release can both leave the
// player touching the same face. Plain data so the same contact survives hot reload.
struct ArenaContact {
  bool latched = false;
  Vector origin;
  Vector outward;
  [[nodiscard]] bool Deny(const ArenaSweep& hit);
  void Observe(Vector center);
};

}  // namespace cvap::cv
#endif  // SRC_CV_INCLUDE_CV_ARENA_CONTACT_H_
