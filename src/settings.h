// The settings --set takes. A few have names of their own, for players; core.NAME is any of xbased's.
#pragma once

#include "common.h"

namespace pogue {

// Takes NAME=VALUE; returns what is wrong with it, or nothing
std::string Set(const std::string& text);
const std::string& Get(const std::string& name);
bool On(const std::string& name);
int PrintSettings();

// Times the console's resolution. `memory` is the graphics card's own, in MiB, 0 for a processor's graphics;
// `height` of the display, in pixels
int ResolutionScale(int memory, int height);
// The console's number for the player's language
int Language();
// What xbased is told, as its own NAME=VALUE
std::vector<std::string> CoreOptions(int scale, bool fast_disc);

} // namespace pogue
