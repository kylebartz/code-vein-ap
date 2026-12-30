// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Development only. Synchronous handoff for one mouse and one inventory owner.
#ifndef SRC_CV_INCLUDE_CV_POINTER_RECEIVER_H_
#define SRC_CV_INCLUDE_CV_POINTER_RECEIVER_H_

#include <cstdint>

#ifdef CVAP_DEV
namespace cvap::cv {

// These are opaque identifiers, never game addresses. Replace the generation on
// every root or attachment change. Revalidate the original selection and focus
// targets even while an editor has focus. Supply zero on expiry or uncertainty.
struct PointerOwner {
  uint64_t generation = 0;
  uint64_t selection = 0;
  uint64_t focus = 0;
  bool operator==(const PointerOwner&) const = default;
};

struct PointerHit {
  PointerOwner owner;
  // Stable, nonzero identifier of an enabled private control. Zero means stock
  // outside the dialog, or its blocking background while modal.
  uint64_t control = 0;
  bool modal = false;
};

enum class PointerButton : uint8_t { kPrimary, kSecondary, kMiddle };
enum class PointerCapture : uint8_t { kNone, kAcquire, kRelease };
enum class PointerAction : uint8_t { kNone, kPress, kRelease, kCancel };

struct PointerReply {
  bool consumed = false;
  PointerCapture capture = PointerCapture::kNone;
  PointerAction action = PointerAction::kNone;
};

// Route before stock dispatch. Forward a primary Press and exactly one Release
// (off-target on Cancel) to the policy. Apply the reply before another event.
// Capture loss requires an independent release observer through CanDetach().
class PointerReceiver {
 public:
  explicit PointerReceiver(PointerOwner owner);
  PointerReceiver(const PointerReceiver&) = delete;
  PointerReceiver& operator=(const PointerReceiver&) = delete;
  ~PointerReceiver() = default;
  PointerReceiver(PointerReceiver&&) = delete;
  PointerReceiver& operator=(PointerReceiver&&) = delete;

  [[nodiscard]] PointerReply Down(PointerButton button, PointerHit hit);
  // captured means this receiver still owns native capture at the up event.
  [[nodiscard]] PointerReply Up(PointerButton button, PointerHit hit, bool captured);
  void Observe(PointerOwner owner, bool modal);
  void CaptureLost();
  void Stop();
  // Hide the dialog and clear drafts on retirement. Keep routing held ups.
  [[nodiscard]] bool Retired() const { return owner_.generation == 0; }
  [[nodiscard]] bool CanRestore(PointerOwner owner) const;
  [[nodiscard]] bool CanDetach() const;

 private:
  PointerOwner owner_;
  uint64_t pressed_ = 0;
  unsigned held_ = 0;
  unsigned stock_ = 0;
  bool modal_ = false;
  bool cancelled_ = false;
  bool capture_requested_ = false;
};

}  // namespace cvap::cv
#endif
#endif  // SRC_CV_INCLUDE_CV_POINTER_RECEIVER_H_
