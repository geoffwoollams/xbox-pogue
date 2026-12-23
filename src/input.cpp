#include "input.h"

#include <algorithm>
#include <cstdlib>
#include <map>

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
bool s_rumble = true;

int PlayerOf(const std::string& id)
{
  const auto it = s_players.find(id);
  return it == s_players.end() ? 0 : it->second;
}

// The controller's model, and which of several alike it is: the same next time
std::string IdOf(SDL_JoystickID joystick)
{
  char guid[33];
  SDL_GUIDToString(SDL_GetJoystickGUIDForID(joystick), guid, sizeof guid);
  std::string id = guid;
  for (int count = 2; std::any_of(s_devices.begin(), s_devices.end(), [&](const auto& d) { return d.second.id == id; }); ++count)
    id = std::string(guid) + "#" + std::to_string(count);
  return id;
}

void Add(SDL_JoystickID joystick)
{
  if (s_devices.count(joystick)) return;
  Device device;
  device.gamepad = SDL_OpenGamepad(joystick);
  if (!device.gamepad) return;
  device.id = IdOf(joystick);
  device.player = PlayerOf(device.id);
  const char* name = SDL_GetGamepadName(device.gamepad);
  Log("controller: %s, %s, player %d", device.id.c_str(), name ? name : "", device.player + 1);
  s_devices[joystick] = device;
}

void Shake(Device& device, uint16_t strong, uint16_t weak)
{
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

int PrintControllers()
{
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
  if (!SDL_Init(SDL_INIT_GAMEPAD)) return Fail("controllers-failed", std::string("the controllers can't be read: ") + SDL_GetError());
  Json json;
  json.Open('[');
  int count = 0;
  SDL_JoystickID* all = SDL_GetGamepads(&count);
  for (int i = 0; i < count; ++i)
  {
    Device& device = s_devices[all[i]];
    device.id = IdOf(all[i]);
    const char* name = SDL_GetGamepadNameForID(all[i]);
    json.Open('{').Key("id").Text(device.id).Key("name").Text(name ? name : "").Close('}');
  }
  SDL_free(all);
  json.Close(']').Print();
  SDL_Quit();
  return 0;
}

namespace input {

void Open(bool rumble)
{
  s_rumble = rumble;
  s_devices[0].id = "keyboard";
  s_devices[0].player = PlayerOf("keyboard");
  int count = 0;
  SDL_JoystickID* all = SDL_GetGamepads(&count);
  for (int i = 0; i < count; ++i) Add(all[i]);
  SDL_free(all);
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
    case SDL_EVENT_GAMEPAD_ADDED: Add(event.gdevice.which); break;
    case SDL_EVENT_GAMEPAD_REMOVED:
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
