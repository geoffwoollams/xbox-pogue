// Running a game: the window, the menu over it, and the loop that joins them.
#pragma once

#include "common.h"

namespace pogue {

constexpr int STATE_SLOTS = 10;

struct Launch
{
  std::string path, title;
  int state = 0; // from 1; 0: from the game's start
  bool windowed = false;
  std::vector<std::string> patches; // by name
  std::vector<std::string> content; // paths of downloadable content and updates
};

int Play(const Launch& launch);

} // namespace pogue
