// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "cv/events.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <variant>
#include <vector>

#include "doctest/doctest.h"

#include "ue/game_thread.h"
#include "ue/task_queue.h"

namespace cvap {

namespace {

// Runs fn with a GameThread token: on this thread, as the queue's own.
void OnGameThread(const std::function<void(ue::GameThread)>& fn) {
  ue::TaskQueue queue;
  queue.RunQueued();
  REQUIRE(queue.Run(fn, std::chrono::seconds(1)));
}

// What each subscriber got: its name and the event's tick and character.
std::vector<std::string>& Got() {
  static std::vector<std::string> got;
  return got;
}
std::string Describe(const cv::Event& event) {
  return std::to_string(event.tick) + " " + std::get<cv::PlayerDied>(event.data).character;
}
void First(ue::GameThread /*game_thread*/, const cv::Event& event) {
  Got().push_back("first " + Describe(event));
}
void Second(ue::GameThread /*game_thread*/, const cv::Event& event) {
  Got().push_back("second " + Describe(event));
}

void EmitDeath(uint64_t tick, const char* character) {
  OnGameThread([&](ue::GameThread game_thread) {
    cv::Emit(game_thread,
             {.tick = tick, .data = cv::PlayerDied{.character = character, .level = "MainGame"}});
  });
}

TEST_CASE("each subscriber gets each event, in the order they subscribed") {
  Got().clear();
  cv::Subscribe(&Second);
  cv::Subscribe(&First);
  EmitDeath(7, "BP_Player_C_0");
  EmitDeath(9, "BP_Player_C_1");
  cv::Unsubscribe(&First);
  cv::Unsubscribe(&Second);
  CHECK_EQ(Got(), std::vector<std::string>{"second 7 BP_Player_C_0", "first 7 BP_Player_C_0",
                                           "second 9 BP_Player_C_1", "first 9 BP_Player_C_1"});
}

TEST_CASE("subscribing twice is once, and an unsubscribed one gets nothing") {
  Got().clear();
  cv::Subscribe(&First);
  cv::Subscribe(&First);
  cv::Subscribe(&Second);
  EmitDeath(1, "a");
  cv::Unsubscribe(&First);
  cv::Unsubscribe(&First);  // not subscribed any more: nothing happens
  EmitDeath(2, "b");
  cv::Unsubscribe(&Second);
  EmitDeath(3, "c");  // no subscriber
  CHECK_EQ(Got(), std::vector<std::string>{"first 1 a", "second 1 a", "second 2 b"});
}

}  // namespace

}  // namespace cvap
