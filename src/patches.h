// Patches and cheats for games: what there is for one, and turning them on by name.
#pragma once

#include "discs.h"

namespace pogue {

// Where they are kept: in the data folder, laid out as xbased's own mods/ and cheats/; and the few beside the program
fs::path PatchFolder();
fs::path ShippedFolder();

struct ChosenPatches
{
  std::vector<std::string> patches; // for the run (RunStart.patches)
  std::vector<std::string> options; // for xbased's settings
};

int PrintPatches(const std::string& path);
// False: `wrong` is the name that there is none of for this game
bool ChoosePatches(const Game& game, const std::vector<std::string>& names, ChosenPatches* chosen, std::string* wrong);

} // namespace pogue
