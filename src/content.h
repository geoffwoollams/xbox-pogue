// Downloadable content and updates, which belong to a game that is elsewhere: folders as a console's hard disk has them.
#pragma once

#include "discs.h"

namespace pogue {

// Whether this folder is, or holds, a game's content or update: a default.xbe in it is no game of its own
bool IsContent(const fs::path& folder);

// list PATH [--game GAME]. Returns what the program ends with, and -1 for something it doesn't know
int Content(const std::vector<std::string>& args);

// Lets the game use what is at these paths where it is. What can't be used is named in the log
void UseContent(const std::vector<std::string>& paths, const Game& game, const fs::path& hard_disk);

} // namespace pogue
