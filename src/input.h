// Controllers and the keyboard as the console's controllers.
#pragma once

#include "common.h"
#include "run.h"

#include <SDL3/SDL.h>

namespace pogue {

// --player's DEVICE=N. Returns whether it makes sense
bool AddPlayer(const std::string& value);
int PrintControllers();

namespace input {

void Open(bool rumble);
void Close();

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
