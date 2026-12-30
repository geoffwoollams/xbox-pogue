#include "discs.h"

#include "content.h"
#include "icon.h"
#include "run.h"

extern "C" {
#include "native/core/xdvdfs.h"
}

#include <SDL3/SDL_surface.h>

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <set>

namespace pogue {

namespace {

constexpr int DEEPEST = 12;          // folders in folders that are looked in
constexpr size_t MOST_ICON = 4 << 20;
constexpr uint8_t A_FOLDER = 0x10;  // in a disc's directory

uint32_t Read32(const uint8_t* p) { return nc_rd32(p); }

class Disc
{
public:
  explicit Disc(const std::string& file)
  {
    const int handle = open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (handle < 0) return;
    char magic[4] = "";
    image_ = pread(handle, magic, 4, 0) != 4 || std::memcmp(magic, "XBEH", 4); // else a folder's default.xbe
    good_ = nc_disc_open(&disc_, handle);
    if (!good_) close(handle);
  }
  ~Disc() { if (good_) nc_disc_close(&disc_); }
  Disc(const Disc&) = delete;

  bool Good() const { return good_; }
  std::optional<NcDiscFile> Find(const char* name) const
  {
    NcDiscFile file;
    if (!nc_disc_find(&disc_, name, &file)) return {};
    return file;
  }
  std::optional<std::vector<uint8_t>> Read(const NcDiscFile& file, uint64_t at, size_t size) const
  {
    std::vector<uint8_t> out(size);
    if (at + size > file.size || !nc_disc_read(&disc_, &file, at, out.data(), size)) return {};
    return out;
  }

  // Whether every file is there to its end: an image cut short has them in its directories, but not in it
  bool Whole() const
  {
    if (!image_) return true;
    uint64_t end = 0;
    std::set<uint32_t> seen;
    if (!Measure({disc_.root_sector, disc_.root_size, A_FOLDER}, 0, &seen, &end)) return false;
    // The last sector may be cut off where the file ends
    return disc_.part_off + end <= nc_disc_image_size(&disc_);
  }

private:
  bool Measure(const NcDiscFile& folder, int depth, std::set<uint32_t>* seen, uint64_t* end) const
  {
    if (!folder.size || depth > 32 || !seen->insert(folder.sector).second) return true;
    if (folder.size > NC_DISC_DIR_MAX) return false;
    const auto table = Read(folder, 0, folder.size);
    if (!table) return false;
    std::vector<NcDiscFile> inside;
    nc_disc_dir_each(table->data(), folder.size, [](void* out, const uint8_t* entry) {
      static_cast<std::vector<NcDiscFile>*>(out)->push_back({Read32(entry + 4), Read32(entry + 8), entry[12]});
      return false;
    }, &inside);
    for (const NcDiscFile& file : inside)
    {
      if (file.size) *end = std::max(*end, uint64_t(file.sector) * NC_XDVDFS_SECTOR + file.size);
      if (file.attr & A_FOLDER && !Measure(file, depth + 1, seen, end)) return false;
    }
    return true;
  }

  NcDisc disc_{};
  bool good_ = false, image_ = true;
};

} // namespace

std::string Utf8(const uint8_t* text, size_t most)
{
  std::string out;
  for (size_t i = 0; i < most; ++i)
  {
    uint32_t c = nc_rd16(text + i * 2);
    if (!c) break;
    if (c >= 0xD800 && c < 0xDC00 && i + 1 < most)
    {
      const uint32_t low = nc_rd16(text + i * 2 + 2);
      if (low >= 0xDC00 && low < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00), ++i;
    }
    if (c < 0x20 || (c >= 0xD800 && c < 0xE000)) continue;
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += char(0xC0 | c >> 6), out += char(0x80 | (c & 63));
    else if (c < 0x10000) out += char(0xE0 | c >> 12), out += char(0x80 | (c >> 6 & 63)), out += char(0x80 | (c & 63));
    else
      out += char(0xF0 | c >> 18), out += char(0x80 | (c >> 12 & 63)), out += char(0x80 | (c >> 6 & 63)), out += char(0x80 | (c & 63));
  }
  const size_t start = out.find_first_not_of(' ');
  return start == out.npos ? "" : out.substr(start, out.find_last_not_of(' ') + 1 - start);
}

namespace {

// The program's certificate and picture. The places in it are addresses in memory, its headers' from its base on
bool ReadProgram(const Disc& disc, const NcDiscFile& file, Game* game)
{
  const auto start = disc.Read(file, 0, 0x178);
  if (!start || std::memcmp(start->data(), "XBEH", 4)) return false;
  const uint32_t base = Read32(&(*start)[0x104]), size = Read32(&(*start)[0x108]);
  if (size < 0x178 || size > (1 << 20)) return false;
  const auto headers = disc.Read(file, 0, size);
  if (!headers) return false;
  const uint8_t* h = headers->data();
  const auto place = [&](uint32_t address, size_t length) -> const uint8_t* {
    return address >= base && address - base < size && length <= size - (address - base) ? h + (address - base) : nullptr;
  };
  const uint8_t* certificate = place(Read32(h + 0x118), 0xB0);
  if (!certificate) return false;
  game->title_id = Read32(certificate + 8);
  game->name = Utf8(certificate + 0x0C, 40);
  game->regions = Read32(certificate + 0xA0);
  game->version = Read32(certificate + 0xAC);
  // The picture for the console's list of saved games is the larger one
  for (const char* wanted : {"$$XTIMAGE", "$$XSIMAGE"})
    for (uint32_t i = 0; i < std::min(Read32(h + 0x11C), 256u) && game->icon.empty(); ++i)
    {
      const uint8_t* section = place(Read32(h + 0x120) + i * 0x38, 0x38);
      const uint8_t* name = section ? place(Read32(section + 0x14), std::strlen(wanted) + 1) : nullptr;
      if (!name || std::memcmp(name, wanted, std::strlen(wanted) + 1)) continue;
      const uint32_t length = Read32(section + 0x10);
      if (!length || length > MOST_ICON) continue;
      if (const auto picture = disc.Read(file, Read32(section + 0x0C), length))
        game->icon = ReadXpr(picture->data(), picture->size(), &game->icon_width, &game->icon_height);
    }
  return true;
}

// A file of the folder, however its name is spelled
fs::path FileIn(const fs::path& folder, const char* name)
{
  std::error_code error;
  for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    if (Lower(it->path().filename().string()) == name && it->is_regular_file(error)) return it->path();
  return {};
}

} // namespace

std::optional<Game> ReadGame(const fs::path& path, const std::string& file, Problem* problem)
{
  const std::string shown = path.string();
  const Disc disc(file);
  if (!disc.Good())
  {
    *problem = {"not-a-game", "not an Xbox game: " + shown};
    return {};
  }
  const auto program = disc.Find("default.xbe");
  if (!program)
  {
    // Discs of both consoles look the same from outside
    if (disc.Find("default.xex")) *problem = {"xbox-360", "an Xbox 360 game, not one for the original Xbox: " + shown};
    else *problem = {"not-a-game", "no game is on this disc: " + shown};
    return {};
  }
  Game game;
  game.path = path;
  game.file = file;
  if (!disc.Whole() || !ReadProgram(disc, *program, &game))
  {
    *problem = {"incomplete", "the game's files are damaged or incomplete: " + shown};
    return {};
  }
  if (game.name.empty()) game.name = path.stem().string();
  return game;
}

namespace {

bool LooksLikeImage(const fs::path& path)
{
  const std::string name = Lower(path.filename().string());
  const auto ends = [&](std::string_view with) { return name.size() > with.size() && name.compare(name.size() - with.size(), with.size(), with) == 0; };
  // The second half of an image in two belongs to the first
  if (ends(".2.iso") || ends(".2.cci") || ends(".2.xiso")) return false;
  return ends(".iso") || ends(".xiso") || ends(".cci") || ends(".chd");
}

void Search(const fs::path& folder, int depth, std::vector<Game>* games, Problem* problem)
{
  if (IsContent(folder)) return;
  if (const fs::path program = FileIn(folder, "default.xbe"); !program.empty())
  {
    if (auto game = ReadGame(folder, program.string(), problem)) games->push_back(std::move(*game));
    return;
  }
  if (!FileIn(folder, "default.xex").empty())
  {
    *problem = {"xbox-360", "an Xbox 360 game, not one for the original Xbox: " + folder.string()};
    return;
  }
  std::vector<fs::path> files, folders;
  std::error_code error;
  for (fs::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
  {
    std::error_code each;
    if (it->is_directory(each) && !it->is_symlink(each)) folders.push_back(it->path());
    else if (it->is_regular_file(each) && LooksLikeImage(it->path())) files.push_back(it->path());
  }
  std::sort(files.begin(), files.end());
  std::sort(folders.begin(), folders.end());
  for (const fs::path& file : files)
    if (auto game = ReadGame(file, file.string(), problem)) games->push_back(std::move(*game));
  if (depth < DEEPEST)
    for (const fs::path& each : folders) Search(each, depth + 1, games, problem);
}

} // namespace

std::string Game::Key() const
{
  char key[32];
  std::snprintf(key, sizeof key, "%08X.%u", title_id, version);
  return key;
}

std::vector<Game> FindGames(const std::string& given, Problem* problem)
{
  std::error_code error;
  const fs::path path = fs::absolute(given, error).lexically_normal();
  const fs::file_status status = fs::status(path, error);
  std::vector<Game> games;
  if (!fs::exists(status))
  {
    *problem = {"no-file", "the game's files are missing"};
    return games;
  }
  *problem = {"no-game", "no Xbox game was found there"};
  const std::string name = Lower(path.filename().string());
  if (fs::is_directory(status)) Search(path.has_filename() ? path : path.parent_path(), 0, &games, problem);
  else if (name == "default.xbe" || name == "default.xex") Search(path.parent_path(), DEEPEST, &games, problem);
  else if (access(path.c_str(), R_OK)) *problem = {"no-permission", "the game's files can't be read: " + path.string()};
  else if (auto game = ReadGame(path, path.string(), problem)) games.push_back(std::move(*game));
  return games;
}

int PrintGames(const std::string& path, const std::string& icons)
{
  run_set_log(nullptr);
  Problem problem;
  const std::vector<Game> games = FindGames(path, &problem);
  if (games.empty()) return Fail(problem.code.c_str(), problem.message);
  std::error_code error;
  if (!icons.empty()) fs::create_directories(icons, error);
  Json json;
  json.Open('[');
  for (const Game& game : games)
  {
    char id[16];
    std::snprintf(id, sizeof id, "%08X", game.title_id);
    json.Open('{').Key("path").Text(game.path.string()).Key("name").Text(game.name).Key("title_id").Text(id);
    json.Key("version").Number(game.version).Key("regions").Open('[');
    if (game.regions & 1) json.Text("NTSC-U");
    if (game.regions & 2) json.Text("NTSC-J");
    if (game.regions & 4) json.Text("PAL");
    json.Close(']').Key("icon");
    std::string icon;
    if (!icons.empty() && !game.icon.empty())
    {
      const fs::path file = fs::absolute(icons, error) / (game.Key() + ".png");
      SDL_Surface* picture = SDL_CreateSurfaceFrom(game.icon_width, game.icon_height, SDL_PIXELFORMAT_RGBA32,
                                                   const_cast<uint8_t*>(game.icon.data()), game.icon_width * 4);
      if (picture && SDL_SavePNG(picture, file.c_str())) icon = file.string();
      SDL_DestroySurface(picture);
    }
    if (icon.empty()) json.Null();
    else json.Text(icon);
    json.Close('}');
  }
  json.Close(']').Print();
  return 0;
}

} // namespace pogue
