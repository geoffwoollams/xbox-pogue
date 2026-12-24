#include "settings.h"
#include "names.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>

namespace pogue {

namespace {

struct Setting
{
  const char* name;
  const char* fallback;
  std::vector<const char*> values; // empty: a number from `least` to `most`, or addresses if both are 0, or a name if `most` is less
  int least, most;
  const char* about;
};

const std::vector<const char*> SWITCH = {"on", "off"};

const Setting SETTINGS[] = {
  {"resolution", "auto", {"auto", "1", "2", "3", "4", "5", "6", "7", "8"}, 0, 0,
   "Times the console's resolution games are drawn at; auto goes by the graphics card and the display"},
  {"widescreen", "off", SWITCH, 0, 0, "The console says the television is 16:9: games that know it fill the picture, others stay 4:3"},
  {"language", "auto", {"auto", "en", "ja", "de", "fr", "es", "it", "ko", "zh", "pt"}, 0, 0,
   "The console's language; auto: the desktop's. Games without it are in English"},
  {"sixty_hz", "on", SWITCH, 0, 0, "European games that can run at 60 Hz do"},
  {"fast_loading", "off", SWITCH, 0, 0, "The disc is read as fast as the computer can; a few games have trouble with it"},
  {"picture", "smooth", {"smooth", "fsr", "sharp"}, 0, 0, "How the picture is made larger; fsr is sharper than smooth"},
  {"smooth_edges", "off", SWITCH, 0, 0, "Softens the edges of 3D (FXAA)"},
  {"surround", "off", SWITCH, 0, 0, "5.1 sound"},
  {"rumble", "on", SWITCH, 0, 0, "The controller shakes"},
  {"system_link", "on", SWITCH, 0, 0, "Games that could link consoles find others on the networks this computer is on, VPNs too"},
  {"lan_peers", "", {}, 0, 0,
   "Where else to look for them: addresses or names, separated by commas, each with :PORT if it isn't 3075"},
  {"player_name", "", {}, 0, -1,
   "The player's name, for games that take one from the console: up to 15 letters without accents, digits and single spaces, "
   "a letter first. Without it a word is drawn from a list and kept"},
  {"show_fps", "off", SWITCH, 0, 0, "Frames a second in a corner of the picture"},
  {"volume", "last", {}, 0, 100, "0 to 100; without it, as it was last time"},
};

std::map<std::string, std::string> s_set;

const Setting* Find(const std::string& name)
{
  for (const Setting& setting : SETTINGS)
    if (name == setting.name) return &setting;
  return nullptr;
}

} // namespace

std::string Set(const std::string& text)
{
  const size_t equals = text.find('=');
  if (equals == text.npos) return "--set takes NAME=VALUE, not " + text;
  const std::string name = text.substr(0, equals), value = text.substr(equals + 1);
  if (name.compare(0, 5, "core.") != 0)
  {
    const Setting* setting = Find(name);
    if (!setting) return "there is no setting " + name;
    if (!setting->values.empty())
    {
      if (std::none_of(setting->values.begin(), setting->values.end(), [&](const char* v) { return value == v; }))
        return name + " can't be " + value;
    }
    else if (setting->most < 0)
    {
      if (!value.empty() && !names_valid(value.c_str())) return name + " can't be " + value;
    }
    else if (!setting->most)
    {
      if (value.size() > 1000 || std::any_of(value.begin(), value.end(), [](unsigned char c) { return !std::isalnum(c) && !std::strchr(".-_:, ", c); }))
        return name + " can't be " + value;
    }
    else if (value.empty() || value.size() > 3 || value.find_first_not_of("0123456789") != value.npos ||
             std::atoi(value.c_str()) < setting->least || std::atoi(value.c_str()) > setting->most)
      return name + " can't be " + value;
  }
  s_set[name] = value;
  return {};
}

const std::string& Get(const std::string& name)
{
  const auto it = s_set.find(name);
  if (it == s_set.end()) return s_set[name] = Find(name)->fallback;
  return it->second;
}

bool On(const std::string& name) { return Get(name) == "on"; }

int PrintSettings()
{
  Json json;
  json.Open('[');
  for (const Setting& setting : SETTINGS)
  {
    json.Open('{').Key("name").Text(setting.name).Key("default").Text(setting.fallback);
    if (setting.most < 0) json.Key("list").Text("NAME");
    else if (setting.values.empty() && !setting.most) json.Key("list").Text("HOST[:PORT],...");
    else if (setting.values.empty()) json.Key("least").Number(setting.least).Key("most").Number(setting.most);
    else
    {
      json.Key("values").Open('[');
      for (const char* value : setting.values) json.Text(value);
      json.Close(']');
    }
    json.Key("about").Text(setting.about).Close('}');
  }
  // Not for --set: a program that lists it takes this option of launch
  json.Open('{').Key("name").Text("--only-players").Key("default").Text("off").Key("option").Bool(true);
  json.Key("about").Text("Devices that --player doesn't name are ignored, the keyboard and mouse included").Close('}');
  json.Close(']').Print();
  return 0;
}

int ResolutionScale(int memory, int height)
{
  const std::string& chosen = Get("resolution");
  if (chosen != "auto") return std::atoi(chosen.c_str());
  if (memory < 3500) return 1;
  // The console's picture has 480 lines. More than the display has can't be seen, only paid for
  return std::clamp((height + 479) / 480, 2, 4);
}

int Language()
{
  static const std::map<std::string, int> NUMBERS = {{"en", 1}, {"ja", 2}, {"de", 3}, {"fr", 4}, {"es", 5},
                                                     {"it", 6}, {"ko", 7}, {"zh", 8}, {"pt", 9}};
  std::string language = Get("language");
  if (language == "auto")
  {
    language = "en";
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"})
      if (const char* value = std::getenv(name); value && *value)
      {
        language = std::string(value).substr(0, 2);
        break;
      }
  }
  const auto it = NUMBERS.find(language);
  return it == NUMBERS.end() ? 1 : it->second;
}

std::vector<std::string> CoreOptions(int scale, bool fast_disc)
{
  // 480p, as over the component cable; games ask for it, and look better for it
  const unsigned video = 0x80000 | (On("widescreen") ? 0x10000 : 0);
  char hex[16];
  std::snprintf(hex, sizeof hex, "%x", video);
  std::vector<std::string> options = {
    "version=xbox-pogue " XBOX_POGUE_VERSION,
    "scale=" + std::to_string(scale),
    "lang=" + std::to_string(Language()),
    std::string("video=") + hex,
    std::string("pal60=") + (On("sixty_hz") ? "1" : "0"),
    std::string("devtime=") + (On("fast_loading") || fast_disc ? "0" : "2"),
    std::string("net=") + (On("system_link") ? "lan" : "off"),
    "lanpeers=" + Get("lan_peers"),
    std::string("audio=") + (On("surround") ? "5.1" : "stereo"),
  };
  for (const auto& [name, value] : s_set)
    if (name.compare(0, 5, "core.") == 0) options.push_back(name.substr(5) + "=" + value);
  return options;
}

} // namespace pogue
