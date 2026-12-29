// Controllers and the keyboard as the console's controllers.
#pragma once

#include "common.h"
#include "run.h"

#include <pogue_overlay_sdl3.h>

#include <SDL3/SDL.h>

namespace pogue {

// --player's DEVICE=N. Returns whether it makes sense
bool AddPlayer(const std::string& value);
// --only-players: other devices than --player's are ignored, and those are heard though the window isn't in front
void OnlyPlayers();
int PrintControllers();

namespace input {

// Before SDL looks for controllers
void Prepare();
// After that, and before SDL looks for them too. The helper has SDL keep to those that are this copy's now
void Share(PogueOverlaySDL3* helper);
void Open(bool rumble);
void Close();

// Whether it isn't from a device this copy ignores. For a controller that was just plugged in, ask after Event()
bool IsForUs(const SDL_Event& event);

void Event(const SDL_Event& event);
// The menu has the input: nothing is held, and nothing shakes
void LetGo();
// The game has it again: the sticks are where they are
void TakeUp();

// The players with a controller, a bit each. Player 1 always has one
unsigned Players();
Pad State(int player);
void Rumble(int player, uint16_t strong, uint16_t weak);

} // namespace input
} // namespace pogue
