#include "patches.h"

#include "run.h"

extern "C" {
#include "native/app/mod_fit.h"
#include "native/app/mod_jmp.h"
#include "native/app/win_mods.h"
#include "native/core/xcheat.h"
}

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

namespace pogue {

namespace {

struct Patch
{
  std::string name, kind, author, description;
  std::string option;             // what turns it on for the run
  std::string file; int part = 0; // or a cheat file, and which of its cheats
  int parts = 0;
};

std::string Trim(std::string text)
{
  const size_t start = text.find_first_not_of(" \t\r\n");
  return start == text.npos ? "" : text.substr(start, text.find_last_not_of(" \t\r\n") + 1 - start);
}

// Many of these files are from before UTF-8
std::string Text(const std::string& text)
{
  std::string out;
  const bool valid = ValidUtf8(text);
  for (const unsigned char c : text)
  {
    if (c < 0x20 || c == 0x7F) out += ' ';
    else if (valid || c < 0x80) out += char(c);
    else out += char(0xC0 | c >> 6), out += char(0x80 | (c & 63));
  }
  return Trim(out);
}

std::string Kind(const std::string& name)
{
  const std::string low = Lower(name);
  const auto has = [&](const char* text) { return low.find(text) != low.npos; };
  if (has("fps")) return "frame rate";
  if (has("widescreen") || has("16-9") || has("16x9") || has("21x9")) return "widescreen";
  if (has("720p") || has("480")) return "picture";
  return "other";
}

// Repairs that every run has, in mods/ beside the program under this name: not in the list, as there is nothing to choose
constexpr const char* kRepairs = "system-link";

std::vector<fs::path> Files(const fs::path& folder)
{
  std::vector<fs::path> out;
  std::error_code error;
  for (fs::directory_iterator at(folder, error), end; !error && at != end; at.increment(error)) out.push_back(at->path());
  std::sort(out.begin(), out.end());
  return out;
}

// "Game {Widescreen} (NTSC) [Someone]" is "Widescreen (Someone)"
std::string JmpName(const std::string& id)
{
  const size_t open = id.find('{'), close = id.find('}', open);
  if (open == id.npos || close == id.npos) return id;
  std::string what = id.substr(open + 1, close - open - 1), author;
  if (Lower(what) == "misc") what = "Changes";
  const size_t from = id.rfind('['), to = id.rfind(']');
  if (from != id.npos && to != id.npos && to > from) author = id.substr(from + 1, to - from - 1);
  return author.empty() || Lower(author).find("unknown") != author.npos ? what : what + " (" + author + ")";
}

void AddMod(const fs::path& folder, std::vector<Patch>* out)
{
  const auto text = ReadFile(folder / "mod.txt", 4 << 20);
  if (!text) return;
  Patch patch;
  patch.name = folder.filename().string();
  patch.option = "mod=" + patch.name;
  std::istringstream lines(std::string(text->begin(), text->end()));
  for (std::string line; std::getline(lines, line) && line.compare(0, 1, "[");)
    for (const auto& [key, to] : {std::pair{"name:", &patch.name}, {"author:", &patch.author}, {"description:", &patch.description}})
      if (!line.compare(0, std::strlen(key), key) && !Trim(line.substr(std::strlen(key))).empty()) *to = Trim(line.substr(std::strlen(key)));
  patch.kind = Kind(patch.option + " " + patch.name);
  if (patch.kind == "other") patch.kind = "fix";
  out->push_back(patch);
}

// cheats.txt: [name], then maybe note:
void AddCodes(const fs::path& file, std::vector<Patch>* out)
{
  const auto text = ReadFile(file, 4 << 20);
  if (!text) return;
  std::istringstream lines(std::string(text->begin(), text->end()));
  bool any = false;
  for (std::string line; std::getline(lines, line);)
  {
    line = Trim(line);
    if (line.size() > 2 && line.front() == '[' && line.back() == ']')
    {
      Patch patch;
      patch.name = Trim(line.substr(1, line.size() - 2));
      patch.kind = "cheat";
      patch.option = "cheat=" + patch.name;
      out->push_back(patch);
      any = true;
    }
    else if (any && !line.compare(0, 5, "note:")) out->back().description = Trim(line.substr(5));
  }
}

// A cheat file has many cheats, and may be made for another release of the game
void AddCheats(const fs::path& path, const FitXbe& xbe, std::vector<Patch>* out)
{
  const std::string end = Lower(path.extension().string());
  NcXCheat cheat;
  if ((end != ".etm" && end != ".xbtf") || !nc_xcheat_load(path.c_str(), &cheat)) return;
  if (nc_xcheat_for_title(&cheat, xbe.title_id) && fit_cheat_for_build(cheat.data, cheat.size, xbe.time))
    for (int i = 0; i < cheat.nopts; ++i)
    {
      Patch patch;
      patch.name = Text(cheat.labels[i]);
      patch.kind = "cheat";
      patch.description = Text(cheat.name);
      patch.file = path.string();
      patch.part = i, patch.parts = cheat.nopts;
      if (!patch.name.empty()) out->push_back(patch);
    }
  nc_xcheat_free(&cheat);
}

// The ones that fit the game's program as it is on this disc. The order and what comes first of two alike are as
// nc_win_mods_prepare has them, which turns them on
std::vector<Patch> Find(const Game& game)
{
  std::vector<Patch> out;
  const int disc = open(game.file.c_str(), O_RDONLY | O_CLOEXEC);
  FitXbe xbe{};
  if (disc < 0) return out;
  if (!fit_read_xbe(disc, &xbe))
  {
    close(disc);
    return out;
  }
  char title[16], release[32];
  std::snprintf(title, sizeof title, "%08X", xbe.title_id);
  std::snprintf(release, sizeof release, "%s.%u", title, xbe.version);
  const fs::path kept = PatchFolder(), shipped = ShippedFolder();
  const std::string database = kept.string() + "/";
  std::set<std::string> seen;
  const auto look = [&](const fs::path& folder, bool any_game) {
    for (const fs::path& path : Files(folder))
    {
      std::error_code error;
      const bool is_folder = fs::is_directory(path, error);
      const std::string end = Lower(path.extension().string()), id = is_folder ? path.filename().string() : path.stem().string();
      char why[256] = "";
      if (is_folder)
      {
        if (!any_game && id[0] != '.' && id != kRepairs && seen.insert(Lower(id)).second) AddMod(path, &out);
        continue;
      }
      const bool jmp = nc_jmp_name(path.c_str()), ips = !any_game && end == ".ips";
      if ((!jmp && !ips) || (any_game && nc_jmp_title(path.c_str()) != xbe.title_id)) continue;
      if (!seen.insert(Lower(id)).second) continue;
      Patch patch;
      patch.option = "mod=" + id;
      patch.kind = Kind(id);
      if (jmp)
      {
        JmpInfo info{};
        if (!nc_win_mods_jmp_fits(disc, path.c_str(), &info, why, sizeof why)) continue;
        patch.name = Text(JmpName(id)), patch.author = Text(info.author), patch.description = Text(info.notes);
      }
      else
      {
        if (!nc_win_mods_ips_fits(database.c_str(), disc, folder.c_str(), id.c_str(), why, sizeof why)) continue;
        patch.name = Text(id);
      }
      out.push_back(patch);
    }
  };
  for (const fs::path& root : {kept, shipped})
    for (const char* name : {release, title}) look(root / "mods" / name, false);
  for (const fs::path& root : {shipped, kept}) look(root / "mods", true);
  if (nc_win_mods_widescreen_fits(database.c_str(), disc))
  {
    Patch patch;
    patch.name = "Widescreen", patch.kind = "widescreen", patch.author = "OgXHD", patch.option = "mod=widescreen-db";
    out.push_back(patch);
  }
  AddCodes(kept / "mods" / release / "cheats.txt", &out);
  for (const fs::path& path : Files(kept / "cheats" / title)) AddCheats(path, xbe, &out);
  close(disc);

  // Each is turned on by its name, so no two have the same
  std::map<std::string, int> times;
  std::set<std::string> names;
  for (const Patch& patch : out) names.insert(patch.name);
  for (Patch& patch : out)
    if (times[patch.name]++)
    {
      const std::string name = patch.name;
      if (!patch.description.empty() && patch.kind == "cheat" && names.insert(name + " (" + patch.description + ")").second)
      {
        patch.name = name + " (" + patch.description + ")";
        continue;
      }
      for (int i = 2; !names.insert(patch.name = name + " #" + std::to_string(i)).second; ++i) {}
    }
  return out;
}

} // namespace

fs::path PatchFolder() { return DataFolder() / "patches"; }

fs::path ShippedFolder()
{
  std::error_code error;
  return fs::read_symlink("/proc/self/exe", error).parent_path();
}

int PrintPatches(const std::string& path)
{
  run_set_log(nullptr);
  Problem problem;
  const std::vector<Game> games = FindGames(path, &problem);
  if (games.empty()) return Fail(problem.code.c_str(), problem.message);
  if (games.size() > 1) return Fail("several-games", "there are several games in " + path + ": info gives the path of each");
  Json json;
  json.Open('[');
  for (const Patch& patch : Find(games[0]))
    json.Open('{').Key("name").Text(patch.name).Key("kind").Text(patch.kind).Key("author").Text(patch.author)
      .Key("description").Text(patch.description).Close('}');
  json.Close(']').Print();
  return 0;
}

bool ChoosePatches(const Game& game, const std::vector<std::string>& names, ChosenPatches* chosen, std::string* wrong)
{
  char title[16];
  std::snprintf(title, sizeof title, "%08X", game.title_id);
  std::error_code none;
  const std::vector<fs::path> shipped = Files(ShippedFolder() / "mods"); // folders TITLE and TITLE.VERSION
  if (std::any_of(shipped.begin(), shipped.end(), [&](const fs::path& folder) {
        return folder.filename().string().starts_with(title) && fs::is_directory(folder / kRepairs, none); }))
    chosen->patches.push_back(std::string("mod=") + kRepairs);
  if (names.empty()) return true;
  const std::vector<Patch> all = Find(game);
  std::map<std::string, std::string> files; // each cheat file's cheats, 1 for on
  for (const std::string& name : names)
  {
    const auto patch = std::find_if(all.begin(), all.end(), [&](const Patch& p) { return p.name == name; });
    if (patch == all.end())
    {
      *wrong = name;
      return false;
    }
    if (patch->file.empty())
    {
      chosen->patches.push_back(patch->option);
      continue;
    }
    std::string& states = files.emplace(patch->file, std::string(size_t(patch->parts), '0')).first->second;
    states[size_t(patch->part)] = '1';
  }
  for (const auto& [file, states] : files) chosen->options.push_back("xcheat=" + file + "|" + states);
  return true;
}

} // namespace pogue
