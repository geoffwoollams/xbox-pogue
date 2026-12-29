#include "input.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <tuple>

namespace pogue {

namespace {

constexpr int PLAYERS = 4;

// What a key or a button does. `kind` BUTTON: `which` of PAD_UP...; ANALOGUE: of PAD_A...; AXIS: of SDL's, `toward` that end
enum Kind { NONE, BUTTON, ANALOGUE, AXIS };
struct Part
{
  Kind kind = NONE;
  int which = 0, toward = 0;
};

struct Key
{
  SDL_Scancode code;
  Part part;
};

// By a key's place, so that WASD stays together on every keyboard
const Key KEYS[] = {
  {SDL_SCANCODE_SPACE, {ANALOGUE, PAD_A}},           {SDL_SCANCODE_C, {ANALOGUE, PAD_B}},
  {SDL_SCANCODE_R, {ANALOGUE, PAD_X}},               {SDL_SCANCODE_F, {ANALOGUE, PAD_Y}},
  {SDL_SCANCODE_E, {ANALOGUE, PAD_BLACK}},           {SDL_SCANCODE_Q, {ANALOGUE, PAD_WHITE}},
  {SDL_SCANCODE_Z, {ANALOGUE, PAD_LEFT_TRIGGER}},    {SDL_SCANCODE_X, {ANALOGUE, PAD_RIGHT_TRIGGER}},
  {SDL_SCANCODE_LSHIFT, {BUTTON, PAD_LEFT_STICK}},   {SDL_SCANCODE_V, {BUTTON, PAD_RIGHT_STICK}},
  {SDL_SCANCODE_RETURN, {BUTTON, PAD_START}},        {SDL_SCANCODE_ESCAPE, {BUTTON, PAD_START}},
  {SDL_SCANCODE_TAB, {BUTTON, PAD_BACK}},
  {SDL_SCANCODE_I, {BUTTON, PAD_UP}},                {SDL_SCANCODE_K, {BUTTON, PAD_DOWN}},
  {SDL_SCANCODE_J, {BUTTON, PAD_LEFT}},              {SDL_SCANCODE_L, {BUTTON, PAD_RIGHT}},
  {SDL_SCANCODE_A, {AXIS, SDL_GAMEPAD_AXIS_LEFTX, -1}},      {SDL_SCANCODE_D, {AXIS, SDL_GAMEPAD_AXIS_LEFTX, 1}},
  {SDL_SCANCODE_W, {AXIS, SDL_GAMEPAD_AXIS_LEFTY, -1}},      {SDL_SCANCODE_S, {AXIS, SDL_GAMEPAD_AXIS_LEFTY, 1}},
  {SDL_SCANCODE_LEFT, {AXIS, SDL_GAMEPAD_AXIS_RIGHTX, -1}},  {SDL_SCANCODE_RIGHT, {AXIS, SDL_GAMEPAD_AXIS_RIGHTX, 1}},
  {SDL_SCANCODE_UP, {AXIS, SDL_GAMEPAD_AXIS_RIGHTY, -1}},    {SDL_SCANCODE_DOWN, {AXIS, SDL_GAMEPAD_AXIS_RIGHTY, 1}},
};

// By its place too: the lowest of the four is A, whatever it is called on this controller. The shoulders are the small
// black and white buttons, as the Xbox 360 had it for these games
Part PartFor(int button)
{
  switch (button)
  {
    case SDL_GAMEPAD_BUTTON_SOUTH: return {ANALOGUE, PAD_A};
    case SDL_GAMEPAD_BUTTON_EAST: return {ANALOGUE, PAD_B};
    case SDL_GAMEPAD_BUTTON_WEST: return {ANALOGUE, PAD_X};
    case SDL_GAMEPAD_BUTTON_NORTH: return {ANALOGUE, PAD_Y};
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return {ANALOGUE, PAD_BLACK};
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return {ANALOGUE, PAD_WHITE};
    case SDL_GAMEPAD_BUTTON_BACK: return {BUTTON, PAD_BACK};
    case SDL_GAMEPAD_BUTTON_START: return {BUTTON, PAD_START};
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return {BUTTON, PAD_LEFT_STICK};
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return {BUTTON, PAD_RIGHT_STICK};
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return {BUTTON, PAD_UP};
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return {BUTTON, PAD_DOWN};
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return {BUTTON, PAD_LEFT};
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return {BUTTON, PAD_RIGHT};
    default: return {};
  }
}

struct Device
{
  SDL_Gamepad* gamepad = nullptr; // null: the keyboard
  std::string id;
  int player = 0;
  unsigned buttons = 0;   // PAD_UP...
  unsigned analogues = 0; // a bit for each of PAD_A...
  int axes[SDL_GAMEPAD_AXIS_COUNT] = {};
  uint16_t shake[2] = {};
  uint64_t shaken_at = 0;
};

std::map<std::string, int> s_players; // a device's id: its player, from 0
std::map<SDL_JoystickID, Device> s_devices; // 0: the keyboard
bool s_only; // the devices of s_players are used, and no others
bool s_rumble = true;
PogueOverlaySDL3* s_helper;

int PlayerOf(const std::string& id)
{
  const auto it = s_players.find(id);
  return it == s_players.end() ? 0 : it->second;
}

// Every controller seen since the start, also one that is unplugged now: its id waits for it
struct Known
{
  std::string id;    // the model, and which of several alike it is; empty: not known yet
  std::string model, serial, place; // the last two are empty if the system doesn't say
  SDL_JoystickID joystick = 0;      // 0: unplugged
};
std::vector<Known> s_known;
std::vector<Known> s_unsure; // plugged in, and it can't be told yet which of those that are away each is

// The line that starts with `name`, without it
std::string Line(const fs::path& path, const std::string& name = "")
{
  std::ifstream file(path);
  for (std::string line; std::getline(file, line);)
    if (line.compare(0, name.size(), name) == 0) return line.substr(name.size());
  return {};
}

// What the system says of a controller, without opening it. Its number there changes when it is plugged in again, and so can
// the order SDL finds them in, but not these
Known Look(SDL_JoystickID joystick)
{
  Known known;
  known.joystick = joystick;
  char guid[33];
  SDL_GUIDToString(SDL_GetJoystickGUIDForID(joystick), guid, sizeof guid);
  known.model = guid;
  const char* path = SDL_GetJoystickPathForID(joystick);
  const std::string node = path ? fs::path(path).filename().string() : "";
  fs::path device;
  if (node.compare(0, 5, "event") == 0)
  {
    device = fs::path("/sys/class/input") / node / "device";
    known.serial = Line(device / "uniq"), known.place = Line(device / "phys");
  }
  else if (node.compare(0, 6, "hidraw") == 0)
  {
    device = fs::path("/sys/class/hidraw") / node / "device";
    known.serial = Line(device / "uevent", "HID_UNIQ="), known.place = Line(device / "uevent", "HID_PHYS=");
  }
  else known.place = path ? path : ""; // libusb's, which has the socket in it
  if (known.serial.find_first_not_of("0:-. ") == known.serial.npos) known.serial.clear(); // it has none, and says 000000
  if (device.empty()) return known;
  // Several on one receiver say the same place, but each has an interface of its own: 1-2:1.0
  std::error_code error;
  for (const fs::path& part : fs::canonical(device, error))
  {
    const std::string name = part.string();
    if (std::isdigit(uint8_t(name[0])) && name.find('-') != name.npos && name.find(':') != name.npos) known.place += " " + name;
  }
  return known;
}

// An order that is the same in every program that looks now
bool Before(const Known& a, const Known& b) { return std::tie(a.model, a.serial, a.place) < std::tie(b.model, b.serial, b.place); }

std::vector<Known> LookAtAll()
{
  std::vector<Known> all;
  int count = 0;
  SDL_JoystickID* ids = SDL_GetGamepads(&count);
  for (int i = 0; i < count; ++i) all.push_back(Look(ids[i]));
  SDL_free(ids);
  std::stable_sort(all.begin(), all.end(), Before);
  return all;
}

// The ones that are away and could be this one
std::vector<Known*> Away(const Known& now)
{
  std::vector<Known*> away;
  for (Known& k : s_known)
    if (!k.joystick && k.model == now.model && (k.serial.empty() || now.serial.empty() || k.serial == now.serial)) away.push_back(&k);
  return away;
}

// The one it was before it was unplugged, or null: `away` has several that it could be, or none
Known* Same(const std::vector<Known*>& away, const Known& now)
{
  const auto only = [&](auto fits) {
    Known* found = nullptr;
    int count = 0;
    for (Known* each : away)
      if (fits(*each)) found = each, ++count;
    return count == 1 ? found : nullptr;
  };
  if (Known* k = only([&](const Known& each) { return each.serial == now.serial && each.place == now.place; })) return k;
  return now.serial.empty() ? nullptr : only([&](const Known& each) { return each.serial == now.serial; });
}

void Return(Known& known, const Known& now)
{
  const std::string id = known.id;
  known = now;
  known.id = id;
}

bool IsKnown(SDL_JoystickID joystick)
{
  const auto it = [&](const Known& k) { return k.joystick == joystick; };
  return std::any_of(s_known.begin(), s_known.end(), it) || std::any_of(s_unsure.begin(), s_unsure.end(), it);
}

// Gives a controller that was plugged in its id: the one it had, or the next number of its model. In another socket and without
// a serial number it is the one that is away. When several are, any choice could give a player another's controller, so with
// s_only it waits until there are as many as are away: they then have the same order as before, as when a hub was moved
void Name(const Known& now)
{
  if (IsKnown(now.joystick)) return;
  const std::vector<Known*> away = Away(now);
  if (Known* same = Same(away, now)) Return(*same, now);
  else if (!away.empty() && s_only) s_unsure.push_back(now);
  else
  {
    // (without s_only a new one takes the place of one that is away, whatever its serial number)
    const auto gone = std::find_if(s_known.begin(), s_known.end(), [&](const Known& k) { return !s_only && !k.joystick && k.model == now.model; });
    if (gone != s_known.end()) return Return(*gone, now);
    const auto alike = std::count_if(s_known.begin(), s_known.end(), [&](const Known& k) { return k.model == now.model; });
    s_known.push_back(now);
    s_known.back().id = now.model + (alike ? "#" + std::to_string(alike + 1) : "");
  }
  std::stable_sort(s_unsure.begin(), s_unsure.end(), Before);
  for (size_t i = 0; i < s_unsure.size();)
  {
    const std::string model = s_unsure[i].model;
    size_t end = i;
    while (end < s_unsure.size() && s_unsure[end].model == model) ++end;
    std::vector<Known*> gone = Away(s_unsure[i]);
    if (gone.size() > end - i)
    {
      i = end;
      continue;
    }
    std::stable_sort(gone.begin(), gone.end(), [](const Known* a, const Known* b) { return Before(*a, *b); });
    for (size_t each = 0; each < gone.size(); ++each) Return(*gone[each], s_unsure[i + each]);
    s_unsure.erase(s_unsure.begin() + long(i), s_unsure.begin() + long(i + gone.size()));
    if (gone.empty()) i = end;
  }
}

// Opens the controllers that have an id and a player. With s_only the others aren't opened: nothing comes from them, and nothing
// goes to them
void OpenNew(SDL_JoystickID added)
{
  for (const Known& known : s_known)
  {
    if (!known.joystick || s_devices.count(known.joystick)) continue;
    const char* name = SDL_GetGamepadNameForID(known.joystick);
    if (s_only && !s_players.count(known.id))
    {
      if (known.joystick == added) Log("controller: %s, %s, not used", known.id.c_str(), name ? name : "");
      continue;
    }
    Device device;
    device.gamepad = SDL_OpenGamepad(known.joystick);
    if (!device.gamepad) continue;
    device.id = known.id;
    device.player = PlayerOf(device.id);
    Log("controller: %s, %s, player %d", device.id.c_str(), name ? name : "", device.player + 1);
    s_devices[known.joystick] = device;
    if (!added || known.joystick == added) continue;
    // One that had to wait. The menu hears of it as if it had been plugged in now
    SDL_Event event{};
    event.type = SDL_EVENT_GAMEPAD_ADDED;
    event.gdevice.which = known.joystick;
    SDL_PushEvent(&event);
  }
}

void SetHints()
{
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
  SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS3, "1"); // (an id depends on it)
}

void Shake(Device& device, uint16_t strong, uint16_t weak)
{
  // (one that another program has now is that one's to shake)
  if (device.gamepad && !pogue_overlay_sdl3_hears(s_helper, SDL_GetGamepadID(device.gamepad))) strong = weak = 0;
  // The controller stops by itself after a while, should this program be gone
  const uint64_t now = SDL_GetTicks();
  if (strong == device.shake[0] && weak == device.shake[1] && (!(strong | weak) || now - device.shaken_at < 1000)) return;
  device.shake[0] = strong, device.shake[1] = weak;
  device.shaken_at = now;
  if (device.gamepad && s_rumble) SDL_RumbleGamepad(device.gamepad, strong, weak, strong | weak ? 2000 : 0);
}

void Press(Device& device, const Part& part, bool down)
{
  unsigned& all = part.kind == BUTTON ? device.buttons : device.analogues;
  const unsigned bit = part.kind == BUTTON ? unsigned(part.which) : 1u << part.which;
  if (part.kind == BUTTON || part.kind == ANALOGUE) all = down ? all | bit : all & ~bit;
  // The key pressed last counts, and letting go of the other one changes nothing
  else if (part.kind == AXIS && down) device.axes[part.which] = part.toward * 32767;
  else if (part.kind == AXIS && device.axes[part.which] == part.toward * 32767) device.axes[part.which] = 0;
}

} // namespace

bool AddPlayer(const std::string& value)
{
  const size_t equals = value.rfind('=');
  if (equals == value.npos || !equals || equals + 2 != value.size()) return false;
  const int player = value[equals + 1] - '0';
  if (player < 1 || player > PLAYERS) return false;
  s_players[value.substr(0, equals)] = player - 1;
  return true;
}

void OnlyPlayers() { s_only = true; }

int PrintControllers()
{
  SetHints();
  if (!SDL_Init(SDL_INIT_GAMEPAD)) return Fail("controllers-failed", std::string("the controllers can't be read: ") + SDL_GetError());
  Json json;
  json.Open('[');
  for (const Known& now : LookAtAll())
  {
    Name(now);
    const char* name = SDL_GetGamepadNameForID(now.joystick);
    json.Open('{').Key("id").Text(s_known.back().id).Key("name").Text(name ? name : "").Close('}');
  }
  json.Close(']').Print();
  SDL_Quit();
  return 0;
}

namespace input {

void Prepare()
{
  SetHints();
  if (!s_only) return;
  // Several copies are played side by side, and only one of their windows is in front
  SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1", SDL_HINT_OVERRIDE);
  // SDL opens some controllers only to see what they are. It leaves models alone that nobody has here. (Two Joy-Cons are a model
  // of their own, and it has to see each)
  std::string models;
  for (const auto& [id, player] : s_players)
  {
    if (id == "keyboard") continue;
    Uint16 vendor = 0, product = 0;
    SDL_GetJoystickGUIDInfo(SDL_StringToGUID(id.substr(0, 32).c_str()), &vendor, &product, nullptr, nullptr);
    if (!vendor || vendor == 0x057E) return;
    char model[20];
    std::snprintf(model, sizeof model, "0x%04x/0x%04x,", vendor, product);
    models += model;
  }
  SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, models.empty() ? "0x0000/0x0000" : models.c_str());
}

void Share(PogueOverlaySDL3* helper)
{
  s_helper = helper;
  if (!s_only) return;
  std::vector<const char*> ids;
  for (const auto& [id, player] : s_players) ids.push_back(id.c_str());
  static const char* none;
  pogue_overlay_sdl3_give(helper, ids.empty() ? &none : ids.data(), int(ids.size()));
}

void Open(bool rumble)
{
  s_rumble = rumble;
  s_devices[0].id = "keyboard";
  s_devices[0].player = PlayerOf("keyboard");
  for (const Known& now : LookAtAll()) Name(now), OpenNew(now.joystick);
}

void Close()
{
  LetGo();
  for (auto& [id, device] : s_devices)
    if (device.gamepad) SDL_CloseGamepad(device.gamepad);
  s_devices.clear();
}

void Event(const SDL_Event& event)
{
  switch (event.type)
  {
    case SDL_EVENT_GAMEPAD_ADDED:
      if (IsKnown(event.gdevice.which) || !SDL_IsGamepad(event.gdevice.which)) break;
      Name(Look(event.gdevice.which));
      OpenNew(event.gdevice.which);
      break;
    case SDL_EVENT_GAMEPAD_REMOVED:
      for (Known& known : s_known)
        if (known.joystick == event.gdevice.which) known.joystick = 0;
      s_unsure.erase(std::remove_if(s_unsure.begin(), s_unsure.end(), [&](const Known& k) { return k.joystick == event.gdevice.which; }), s_unsure.end());
      if (const auto it = s_devices.find(event.gdevice.which); it != s_devices.end())
      {
        SDL_CloseGamepad(it->second.gamepad);
        s_devices.erase(it);
      }
      break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
      if (const auto it = s_devices.find(event.gbutton.which); it != s_devices.end())
        Press(it->second, PartFor(event.gbutton.button), event.gbutton.down);
      break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
      if (const auto it = s_devices.find(event.gaxis.which); it != s_devices.end() && event.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT)
        it->second.axes[event.gaxis.axis] = event.gaxis.value;
      break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
      if (event.key.repeat) break;
      for (const Key& key : KEYS)
        if (key.code == event.key.scancode) Press(s_devices[0], key.part, event.key.down);
      break;
    default: break;
  }
}

bool IsForUs(const SDL_Event& event)
{
  if (!s_only) return true;
  const auto from = [&](Uint32 first, Uint32 last) { return event.type >= first && event.type <= last; };
  // (every event of a controller has `which` in the same place. That one is gone does no harm to hear)
  if (from(SDL_EVENT_JOYSTICK_AXIS_MOTION, SDL_EVENT_FINGER_DOWN - 1))
    return event.type == SDL_EVENT_GAMEPAD_REMOVED || s_devices.count(event.gdevice.which);
  // The keyboard, the mouse, a pen, a touch screen
  if (from(SDL_EVENT_KEY_DOWN, SDL_EVENT_JOYSTICK_AXIS_MOTION - 1) || from(SDL_EVENT_FINGER_DOWN, SDL_EVENT_CLIPBOARD_UPDATE - 1) ||
      from(SDL_EVENT_PEN_PROXIMITY_IN, SDL_EVENT_CAMERA_DEVICE_ADDED - 1))
    return s_players.count("keyboard");
  return true;
}

void LetGo()
{
  for (auto& [id, device] : s_devices)
  {
    device.buttons = device.analogues = 0;
    std::fill(std::begin(device.axes), std::end(device.axes), 0);
    Shake(device, 0, 0);
  }
}

void TakeUp()
{
  for (auto& [id, device] : s_devices)
    for (int axis = 0; device.gamepad && axis < SDL_GAMEPAD_AXIS_COUNT; ++axis)
      device.axes[axis] = SDL_GetGamepadAxis(device.gamepad, SDL_GamepadAxis(axis));
}

unsigned Players()
{
  unsigned mask = 1;
  for (const auto& [id, device] : s_devices)
    // The keyboard is always there, but only a player's if it was given to them
    if (device.gamepad || s_players.count("keyboard")) mask |= 1u << device.player;
  return mask;
}

Pad State(int player)
{
  Pad pad{};
  int axes[SDL_GAMEPAD_AXIS_COUNT] = {};
  for (const auto& [joystick, device] : s_devices)
  {
    if (device.player != player) continue;
    pad.buttons |= uint16_t(device.buttons);
    for (int i = 0; i < PAD_ANALOGUES; ++i)
      if (device.analogues >> i & 1) pad.analogue[i] = 255;
    for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i)
      if (std::abs(device.axes[i]) > std::abs(axes[i])) axes[i] = device.axes[i];
  }
  const auto trigger = [&](int which, int axis) {
    pad.analogue[which] = std::max(pad.analogue[which], uint8_t(std::clamp(axes[axis], 0, 32767) * 255 / 32767));
  };
  trigger(PAD_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
  trigger(PAD_RIGHT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
  // SDL's sticks go down, the console's up
  const auto stick = [&](int axis, int sign) { return int16_t(std::clamp(axes[axis] * sign, -32768, 32767)); };
  pad.left_x = stick(SDL_GAMEPAD_AXIS_LEFTX, 1), pad.left_y = stick(SDL_GAMEPAD_AXIS_LEFTY, -1);
  pad.right_x = stick(SDL_GAMEPAD_AXIS_RIGHTX, 1), pad.right_y = stick(SDL_GAMEPAD_AXIS_RIGHTY, -1);
  return pad;
}

void Rumble(int player, uint16_t strong, uint16_t weak)
{
  for (auto& [joystick, device] : s_devices)
    if (device.gamepad && device.player == player) Shake(device, strong, weak);
}

} // namespace input
} // namespace pogue
