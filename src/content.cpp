#include "content.h"

#include "discs.h"
#include "run.h"

#include <algorithm>
#include <cstring>
#include <set>

namespace pogue {

namespace {

constexpr int DEEPEST = 12;            // folders in folders that are looked in
constexpr size_t LARGEST = 16 << 20;  // of what describes it

struct Item
{
  fs::path path;       // its folder
  bool update = false, whole = false;
  uint32_t title_id = 0, version = 0, regions = 0;
  std::string name, game;
  std::string file;    // what its folder is called on the console
};

uint32_t Read32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }

std::string Hex(uint32_t number)
{
  char text[16];
  std::snprintf(text, sizeof text, "%08x", number);
  return text;
}

bool IsHex(const std::string& text, size_t length)
{
  return text.size() == length && text.find_first_not_of("0123456789abcdefABCDEF") == text.npos;
}

std::string Called(const fs::path& folder) { return Lower(folder.filename().string()); }

fs::path Within(const fs::path& folder, const char* name)
{
  std::error_code error;
  for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    if (std::error_code each; Lower(it->path().filename().string()) == name && it->is_regular_file(each)) return it->path();
  return {};
}

// What describes it, or nothing: "XCSF" is what tells it from a saved game's
std::vector<uint8_t> Description(const fs::path& folder)
{
  const fs::path file = Within(folder, "contentmeta.xbx");
  auto data = file.empty() ? std::nullopt : ReadFile(file, LARGEST);
  if (!data || data->size() < 0x30 || std::memcmp(&(*data)[0x14], "XCSF", 4)) return {};
  return *data;
}

// "Name=" in the text behind the description's header
std::string NameIn(const std::vector<uint8_t>& data)
{
  static constexpr char wanted[] = "Name=\0";
  for (size_t at = Read32(&data[0x18]); at < data.size() && data.size() - at >= 10; ++at)
  {
    size_t same = 0;
    while (same < 5 && Lower(std::string(1, char(data[at + same * 2]))) == Lower(std::string(1, wanted[same])) && !data[at + same * 2 + 1]) ++same;
    if (same < 5) continue;
    size_t end = at += 10;
    while (end + 1 < data.size() && Read32(std::vector<uint8_t>{data[end], data[end + 1], 0, 0}.data()) >= ' ') end += 2;
    return Utf8(&data[at], (end - at) / 2);
  }
  return {};
}

std::optional<Item> ReadItem(const fs::path& folder)
{
  const std::vector<uint8_t> about = Description(folder);
  const fs::path program = Within(folder, "default.xbe");
  Item item;
  item.path = folder;
  if (!program.empty() && (Called(folder) == "$u" || !about.empty()))
  {
    Problem problem;
    item.update = true, item.file = "$u";
    if (const auto game = ReadGame(folder, program.string(), &problem))
      item.whole = true, item.title_id = game->title_id, item.version = game->version, item.regions = game->regions, item.game = game->name;
    if (!about.empty()) item.name = NameIn(about);
  }
  else if (!about.empty())
  {
    const uint32_t size = Read32(&about[0x18]);
    item.title_id = Read32(&about[0x24]);
    item.whole = size >= 0x30 && size <= about.size();
    if (item.whole) item.name = NameIn(about);
    // It is found by its folder's name, which is made of these two, whatever the player's is called
    item.file = IsHex(folder.filename().string(), 16) ? Called(folder) : Hex(Read32(&about[0x2C])) + Hex(Read32(&about[0x28]));
  }
  else if (IsHex(folder.filename().string(), 16) && Called(folder.parent_path()) == "$c") item.file = Called(folder);
  else return {};
  const std::string above = item.update ? Called(folder.parent_path()) : Called(folder.parent_path().parent_path());
  if (!item.title_id && IsHex(above, 8)) item.title_id = uint32_t(std::stoul(above, nullptr, 16));
  item.whole = item.whole && item.title_id;
  if (!item.title_id) return {};
  if (item.name.empty() && !item.update) item.name = folder.filename().string();
  return item;
}

void Search(const fs::path& folder, int depth, std::vector<Item>* found)
{
  if (auto item = ReadItem(folder)) return found->push_back(std::move(*item));
  // A game's own files are its own business, but its content may be beside them
  const bool game = !Within(folder, "default.xbe").empty();
  std::vector<fs::path> folders;
  std::error_code error;
  for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
  {
    std::error_code each;
    const std::string name = Called(it->path());
    if (it->is_directory(each) && !it->is_symlink(each) && ValidUtf8(it->path().string()) && (!game || name == "$c" || name == "$u" || name == "tdata"))
      folders.push_back(it->path());
  }
  std::sort(folders.begin(), folders.end());
  if (depth < DEEPEST)
    for (const fs::path& each : folders) Search(each, depth + 1, found);
}

std::vector<Item> At(const std::string& given)
{
  std::error_code error;
  fs::path path = fs::absolute(given, error).lexically_normal();
  if (!path.has_filename()) path = path.parent_path();
  std::vector<Item> found;
  const std::string name = Called(path);
  if (fs::is_directory(path, error)) Search(path, 0, &found);
  else if (name == "contentmeta.xbx" || name == "default.xbe")
    if (auto item = ReadItem(path.parent_path())) found.push_back(std::move(*item));
  return found;
}

// Editions for different parts of the world can share a title id: what isn't for this one's isn't for it
bool ForItsRegion(const Item& item, const Game& game)
{
  const uint32_t its = item.regions & 7, own = game.regions & 7;
  return !its || !own || (its & own);
}

bool Exact(const Item& item, const Game& game) { return item.update && item.title_id == game.title_id && item.regions == game.regions; }

uint64_t SizeOf(const fs::path& folder)
{
  uint64_t size = 0;
  std::error_code error;
  for (fs::recursive_directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    if (std::error_code each; it->is_regular_file(each)) size += it->file_size(each);
  return size;
}

} // namespace

bool IsContent(const fs::path& folder)
{
  const std::string name = Called(folder);
  return name == "$c" || name == "$u" || !Description(folder).empty();
}

int Content(const std::vector<std::string>& args)
{
  std::vector<std::string> rest;
  std::string game;
  for (size_t i = 0; i < args.size(); ++i)
  {
    if (args[i] == "--game" && i + 1 < args.size()) game = args[++i];
    else if (args[i].compare(0, 2, "--") == 0) return -1;
    else rest.push_back(args[i]);
  }
  if (rest.size() != 2 || rest[0] != "list") return -1;
  run_set_log(nullptr);
  std::vector<Game> games;
  if (!game.empty())
  {
    Problem problem;
    games = FindGames(game, &problem);
    if (games.empty()) return Fail(problem.code.c_str(), problem.message);
  }
  Json json;
  json.Open('[');
  for (const Item& item : At(rest[1]))
  {
    const char *fits = "unknown", *why = "";
    bool exact = false;
    if (!game.empty())
    {
      fits = "no", why = "another-game";
      for (const Game& each : games)
      {
        if (each.title_id != item.title_id) continue;
        // The console starts the newer of the two programs
        if (!item.update || (item.version >= each.version && ForItsRegion(item, each))) { fits = "yes", why = "", exact = Exact(item, each); break; }
        why = ForItsRegion(item, each) ? "not-newer" : "another-edition";
      }
    }
    std::string id = Hex(item.title_id);
    for (char& c : id) c = char(std::toupper(static_cast<unsigned char>(c)));
    json.Open('{').Key("kind").Text(item.update ? "update" : "dlc").Key("title_id").Text(id).Key("name").Text(item.name);
    json.Key("game").Text(item.game).Key("path").Text(item.path.string()).Key("file").Text(item.file);
    json.Key("size").Number((long long)SizeOf(item.path)).Key("whole").Bool(item.whole).Key("fits").Text(fits).Key("why").Text(why).Key("exact").Bool(exact).Close('}');
  }
  json.Close(']').Print();
  return 0;
}

void UseContent(const std::vector<std::string>& paths, const Game& game, const fs::path& hard_disk)
{
  const std::string title = Hex(game.title_id);
  // What is on the console's hard disk comes first
  const fs::path tdata = hard_disk / "Partition1" / "TDATA";
  std::set<std::string> there;
  std::error_code error;
  for (const std::string& each : {std::string("$c"), std::string("$u")})
    for (fs::directory_iterator it(tdata, error), end; !error && it != end; it.increment(error))
    {
      if (Called(it->path()) != title) continue;
      std::error_code in;
      for (fs::directory_iterator kind(it->path(), in), last; !in && kind != last; kind.increment(in))
      {
        if (Called(kind->path()) != each) continue;
        std::error_code inside;
        for (fs::directory_iterator one(kind->path(), inside); !inside && one != last; one.increment(inside))
          there.insert(each == "$u" ? each : Called(one->path()));
      }
    }
  std::vector<Item> all;
  for (const std::string& path : paths)
  {
    const std::vector<Item> found = At(path);
    if (found.empty()) Log("content: nothing at %s", path.c_str());
    all.insert(all.end(), found.begin(), found.end());
  }
  // Of several updates the one for this very edition, then the newest
  std::stable_sort(all.begin(), all.end(), [&](const Item& a, const Item& b)
  {
    const bool first = Exact(a, game), second = Exact(b, game);
    return first != second ? first : a.version > b.version;
  });
  for (const Item& item : all)
  {
    const char* wrong = nullptr;
    if (!item.whole) wrong = "it is damaged or incomplete";
    else if (item.title_id != game.title_id) wrong = "it belongs to another game";
    else if (item.update && !ForItsRegion(item, game)) wrong = "it was made for another edition";
    else if (item.update && item.version < game.version) wrong = "the game is newer";
    else if (!there.insert(item.file).second) wrong = "it is there already";
    else if (!run_add_content(("\\TDATA\\" + title + (item.update ? "\\$u" : "\\$c\\" + item.file)).c_str(), item.path.c_str())) wrong = "there is too much";
    if (wrong) Log("content: left out, as %s: %s", wrong, item.path.c_str());
    else Log("content: %s is used where it is: %s", item.file.c_str(), item.path.c_str());
  }
}

} // namespace pogue
