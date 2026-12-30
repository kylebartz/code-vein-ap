// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/pointer_receiver.h"

#include <utility>

namespace cvap::cv {
namespace {

constexpr unsigned ButtonBit(PointerButton button) { return 1U << static_cast<unsigned>(button); }

}  // namespace

PointerReceiver::PointerReceiver(PointerOwner owner) : owner_(owner) {
  if (owner.selection == 0 || owner.focus == 0) Stop();
}

void PointerReceiver::Observe(PointerOwner owner, bool modal) {
  if (owner != owner_) Stop();
  if (held_ != 0 && modal != modal_) cancelled_ = true;
  modal_ = modal;
}

PointerReply PointerReceiver::Down(PointerButton button, PointerHit hit) {
  const auto bit = ButtonBit(button);
  // Decide who owns the event before revalidation can dismiss its receiver.
  const bool stock = held_ == 0 && !hit.modal && hit.control == 0;
  Observe(hit.owner, hit.modal);
  if ((stock_ & bit) != 0) return {.consumed = true};
  if (stock) {
    stock_ |= bit;
    return {};
  }

  const bool first = held_ == 0;
  held_ |= bit;
  if (!first || stock_ != 0 || Retired()) {
    cancelled_ = true;
    return {.consumed = true};
  }

  cancelled_ = false;
  capture_requested_ = true;
  if (button == PointerButton::kPrimary) pressed_ = hit.control;
  return {.consumed = true,
          .capture = PointerCapture::kAcquire,
          .action = pressed_ != 0 ? PointerAction::kPress : PointerAction::kNone};
}

PointerReply PointerReceiver::Up(PointerButton button, PointerHit hit, bool captured) {
  const auto bit = ButtonBit(button);
  Observe(hit.owner, hit.modal);
  if ((stock_ & bit) != 0) {
    stock_ &= ~bit;
    return {};
  }
  if ((held_ & bit) == 0) {
    cancelled_ = true;
    return {.consumed = !CanDetach() || hit.modal || hit.control != 0};
  }

  if (capture_requested_ && !captured) CaptureLost();
  held_ &= ~bit;
  PointerReply reply{.consumed = true};
  if (button == PointerButton::kPrimary && pressed_ != 0) {
    const auto down = std::exchange(pressed_, 0);
    reply.action =
        !cancelled_ && down == hit.control ? PointerAction::kRelease : PointerAction::kCancel;
  }
  if (held_ == 0 && std::exchange(capture_requested_, false)) {
    reply.capture = PointerCapture::kRelease;
  }
  return reply;
}

void PointerReceiver::CaptureLost() {
  // Normal release can itself generate capture loss after the last up.
  if (!capture_requested_) return;
  capture_requested_ = false;
  Stop();
}

void PointerReceiver::Stop() {
  owner_ = {};
  cancelled_ = true;
}

bool PointerReceiver::CanRestore(PointerOwner owner) const {
  return !Retired() && held_ == 0 && stock_ == 0 && owner == owner_;
}

bool PointerReceiver::CanDetach() const { return Retired() && held_ == 0; }

}  // namespace cvap::cv
