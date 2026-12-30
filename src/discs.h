// Finding games: disc images, and folders with a default.xbe.
#pragma once

#include "common.h"

namespace pogue {

struct Game
{
  fs::path path;     // the image, or the game's folder
  std::string file;  // what xbased opens: the image, or the folder's default.xbe
  std::string name;
  uint32_t title_id = 0, version = 0, regions = 0;
  std::vector<uint8_t> icon; // red, green, blue, alpha
  int icon_width = 0, icon_height = 0;

  // For the files kept for it: the title id and version
  std::string Key() const;
};

struct Problem
{
  std::string code, message;
};

// The game at `path`, or all in a folder. None: `problem` says why
std::vector<Game> FindGames(const std::string& path, Problem* problem);
// The game at `path`, whose disc or default.xbe is `file`
std::optional<Game> ReadGame(const fs::path& path, const std::string& file, Problem* problem);
// The console's text, to its end or `most` letters
std::string Utf8(const uint8_t* text, size_t most);
int PrintGames(const std::string& path, const std::string& icons);

} // namespace pogue
