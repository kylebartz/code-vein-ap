// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/events.h"

#include <algorithm>
#include <mutex>
#include <vector>

#include "ue/game_thread.h"

namespace cvap::cv {

namespace {

// Subscribing happens on the host's thread, emitting on the game thread. Made on first use and
// never destroyed: no global with a destructor (Google's guide).
struct Subscribers {
  std::mutex mutex;
  std::vector<Subscriber> list;
};

Subscribers& All() {
  static auto& subscribers = *new Subscribers;
  return subscribers;
}

}  // namespace

void Subscribe(Subscriber subscriber) {
  Subscribers& all = All();
  const std::scoped_lock lock(all.mutex);
  if (std::ranges::find(all.list, subscriber) == all.list.end()) all.list.push_back(subscriber);
}

void Unsubscribe(Subscriber subscriber) {
  Subscribers& all = All();
  const std::scoped_lock lock(all.mutex);
  std::erase(all.list, subscriber);
}

void Emit(ue::GameThread game_thread, const Event& event) {
  game_thread.Check();
  // A copy, called outside the lock: a subscriber may take its time, or unsubscribe.
  std::vector<Subscriber> subscribers;
  {
    Subscribers& all = All();
    const std::scoped_lock lock(all.mutex);
    subscribers = all.list;
  }
  for (const Subscriber subscriber : subscribers) subscriber(game_thread, event);
}

}  // namespace cvap::cv
