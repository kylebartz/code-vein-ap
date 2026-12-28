// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The game instance: the studio's UAppGameInstance (its Blueprint is App_GameInstance_C), from the
// engine object's GameEngine.GameInstance. It holds the game's systems (the progress flag table
// among them) and is the world context for the static functions that need one.
#ifndef SRC_CV_INCLUDE_CV_INSTANCE_H_
#define SRC_CV_INCLUDE_CV_INSTANCE_H_

#include "base/error.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::cv {

// The game instance, or an empty handle while there is none. Fails if the module's declarations
// didn't resolve, or the instance isn't an AppGameInstance.
[[nodiscard]] Result<ue::Object> GameInstance(ue::GameThread game_thread);

// The checkpoint definitions (AppGameSingleton.CheckPointDefinition, a CheckPointDefinitionAsset),
// or an empty handle while the game singleton isn't there. Fails if its declarations didn't
// resolve.
[[nodiscard]] Result<ue::Object> CheckPointDefinitions(ue::GameThread game_thread);

// The HUD from the current world context, or an empty handle while it is unavailable.
[[nodiscard]] Result<ue::Object> GameHud(ue::GameThread game_thread, ue::Object world_context);

#ifdef CVAP_DEV
// The game viewport's active World, or an empty value if the viewport has no world.
[[nodiscard]] Result<ue::Object> GameWorld(ue::GameThread game_thread);
#endif

}  // namespace cvap::cv

#endif  // SRC_CV_INCLUDE_CV_INSTANCE_H_
