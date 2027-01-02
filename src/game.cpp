#include "game.h"

#include "content.h"
#include "discs.h"
#include "input.h"
#include "nickname.h"
#include "patches.h"
#include "run.h"
#include "script.h"
#include "settings.h"
#include "watch.h"

#include <SDL3/SDL_vulkan.h>
#include <pogue_overlay_sdl3.h>

#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <semaphore.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iterator>
#include <map>
#include <thread>
#include <utility>

namespace pogue {

namespace {

constexpr uint64_t MOUSE_IDLE = 3000;  // milliseconds
int s_longest_change = 60;             // seconds in which nothing gets done, from one run to the next (tests shorten it)
constexpr int LONGEST_BUILD = 600;     // the same, while the graphics driver makes a shader
constexpr uint64_t LONGEST_QUIET = 30000; // milliseconds in which linked consoles may say nothing in the middle of a match
constexpr uint64_t SHOW_LOADING = 700; // milliseconds without a picture

volatile std::sig_atomic_t s_told_to_end;
void ToldToEnd() { s_told_to_end = 1, watch::End(); }
volatile std::sig_atomic_t s_over; // the game ended well and all is saved: only the program is left to end

// A picture asked of the presenter, which has it a moment later
struct Wanted
{
  fs::path draft, path;
  bool for_menu; // it asked for a screenshot, and waits for the answer
  uint64_t since;
};

struct Layer
{
  uint32_t picture = 0, generation = 0;
};

struct Runner
{
  Game game;
  std::string name; // for the window and screenshots
  fs::path data, hard_disk, states;
  FILE* log = nullptr;

  SDL_Window* window = nullptr;
  PogueOverlay* overlay = nullptr;
  PogueOverlaySDL3* helper = nullptr;
  Layer layers[POGUE_OVERLAY_LAYER_COUNT];
  std::vector<uint32_t> turned; // a layer's pixels in the presenter's order

  std::vector<std::string> options;
  ChosenPatches patches;
  std::string patch_folder, shipped;
  bool running = true, paused = false, muted = false;
  bool menu_pauses = false; // the menu wants the game paused
  uint64_t linked_at = 0; // when the game was last being played with other consoles
  bool shown = false; // the game's first picture was logged
  uint64_t starting = 0, frames_before = 0; // since when there has been no picture, until a run's first
  uint64_t started = 0; // when the first run was going, for the script's turns
  unsigned players = 0;
  std::string error_code, error; // the game ended by one

  std::thread saving;
  std::atomic<bool> saved{false}, saves{false};
  std::string save_problem;
  int save_slot = -1;
  bool save_for_menu = false;

  std::vector<Wanted> wanted;
  int pictures = 0;
  uint64_t mouse_at = 0;
  bool mouse_hidden = false;
  uint64_t looked_at_display = 0;
};
Runner r;

// The X11 window of another program's that ours is to be in, or null
const char* Parent()
{
  const char* parent = std::getenv("POGUE_WINDOW_PARENT");
  return parent && *parent ? parent : nullptr;
}

sem_t s_driver_crashed;

void Crashed(int number, siginfo_t* info, void* context)
{
  // The graphics driver can crash when the card stops working. This thread rests here, and the game is ended by the others
  if ((number == SIGSEGV || number == SIGBUS) && run_graphics_crashed())
  {
    sem_post(&s_driver_crashed);
    for (;;) pause();
  }
  run_finish_log(500);
  char log[160];
  const mcontext_t& at = static_cast<ucontext_t*>(context)->uc_mcontext;
#ifdef __aarch64__
  const auto address = static_cast<unsigned long long>(at.pc);
#else
  const auto address = static_cast<unsigned long long>(at.gregs[REG_RIP]);
#endif
  const int length = std::snprintf(log, sizeof log, "error crashed: signal %d at %#llx, for the address %p\n", number, address, info->si_addr);
  static const char line[] = "xbox-pogue: the game crashed\n";
  static const char json[] = "{\"error\": {\"code\": \"crashed\", \"message\": \"the game crashed\"}}\n";
  [[maybe_unused]] ssize_t wrote = write(LogFile(), log, size_t(length));
  // libwayland can crash if the desktop goes away just now, as when the player logs out
  if (s_over) _exit(0);
  wrote = write(STDERR_FILENO, line, sizeof line - 1);
  wrote = write(STDOUT_FILENO, json, sizeof json - 1);
  // If the graphics driver crashed on a shader, xbased remembers which and leaves it out next time. That isn't safe to do
  // here, so there is a limit on how long it may take
  std::signal(SIGALRM, SIG_DFL);
  alarm(3);
  static bool again = false;
  if (!std::exchange(again, true)) run_crashed();
  std::signal(number, SIG_DFL);
  raise(number);
}

void HandleSignals()
{
  struct sigaction end{};
  end.sa_handler = [](int) { ToldToEnd(); };
  for (const int number : {SIGTERM, SIGINT, SIGHUP}) sigaction(number, &end, nullptr);
  // xbased puts one of its own before that for SIGSEGV and SIGBUS, and passes on what isn't its
  struct sigaction crash{};
  crash.sa_sigaction = Crashed;
  crash.sa_flags = SA_NODEFER | SA_SIGINFO;
  for (const int number : {SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL}) sigaction(number, &crash, nullptr);
}

int StoredVolume()
{
  const std::string& chosen = Get("volume");
  if (chosen != "last") return std::atoi(chosen.c_str());
  const auto text = ReadFile(r.data / "volume", 8);
  return text && !text->empty() ? std::clamp(std::atoi(std::string(text->begin(), text->end()).c_str()), 0, 100) : 100;
}

void SetVolume(int percent)
{
  run_set_volume(percent);
  if (Get("volume") != "last") return;
  const std::string text = std::to_string(percent);
  WriteFile(r.data / "volume", text.data(), text.size());
}

// ---- saved states

// (xbased knows its states by .hxs when it clears out what none of them needs)
fs::path StateFile(int slot) { return r.states / ("slot" + std::to_string(slot + 1) + ".hxs"); }

void ShowSlot(int slot)
{
  struct stat info;
  pogue_overlay_set_slot(r.overlay, slot, stat(StateFile(slot).c_str(), &info) == 0 ? int64_t(info.st_mtime) : 0);
}

// The game goes on until its next frame is done, which this thread has to show: so the state is made on another
bool LoadState(int slot);

void SaveState(int slot, bool for_menu)
{
  if (r.saving.joinable() || watch::Ending() || !run_can_save())
  {
    Log("error state %d: can't be saved now", slot + 1);
    if (for_menu) pogue_overlay_state_result(r.overlay, false);
    return;
  }
  r.save_slot = slot;
  r.save_for_menu = for_menu;
  r.saved = false, r.saves = true;
  r.saving = std::thread([path = StateFile(slot).string()] {
    watch::NameThread();
    const uint64_t start = SDL_GetTicks();
    const char* wrong = run_save_state(path.c_str());
    r.save_problem = wrong ? wrong : "";
    Log("state %d: %s in %d ms", r.save_slot + 1, wrong ? wrong : "saved", int(SDL_GetTicks() - start));
    r.saved = true, r.saves = false;
  });
}

void FinishSaving()
{
  if (!r.saving.joinable()) return;
  r.saving.join();
  ShowSlot(r.save_slot);
  if (r.save_for_menu) pogue_overlay_state_result(r.overlay, r.save_problem.empty());
}

// What the run is at. The end can come at any time, and not from the window's thread if that is stuck
enum { NOT_YET, GOING, STOPPING, CHANGING, ENDING };
std::atomic<int> s_phase{NOT_YET};
void Enter(int phase, int from)
{
  if (!s_phase.compare_exchange_strong(from, phase))
    for (;;) pause(); // the program is being ended meanwhile
}

bool StartRun(const char* state, bool relaunch)
{
  std::vector<const char*> options;
  for (const std::string& option : r.options) options.push_back(option.c_str());
  RunStart start{};
  start.disc = r.game.file.c_str();
  start.hard_disk = r.hard_disk.c_str();
  for (const std::string& option : r.patches.options) options.push_back(option.c_str());
  std::vector<const char*> patches;
  for (const std::string& patch : r.patches.patches) patches.push_back(patch.c_str());
  start.patches = patches.data();
  start.patch_count = int(patches.size());
  start.patch_folder = r.patch_folder.c_str();
  start.shipped_patches = r.shipped.c_str();
  start.options = options.data();
  start.option_count = int(options.size());
  start.state = state;
  start.relaunch = relaunch;
  start.widescreen = On("widescreen");
  start.fxaa = On("smooth_edges");
  start.upscale = Get("picture") == "fsr" ? 1 : Get("picture") == "sharp" ? 2 : 0;
  const char* bad = nullptr;
  run_set_players(r.players = input::Players());  // (xbased forgets them when a run ends)
  if (!r.starting) r.starting = SDL_GetTicks();
  r.frames_before = run_frames();
  if (run_start(&start, &bad)) return s_phase = GOING, true;
  if (bad) r.error_code = "bad-setting", r.error = std::string("there is no setting ") + bad;
  else r.error_code = "cant-start", r.error = "the game could not be started";
  return false;
}

// ---- pictures of the game

void TakePicture(const fs::path& path, bool whole_window, bool for_menu)
{
  // Each has a name of its own: the presenter tells them apart by it
  const fs::path draft = r.data / ("picture" + std::to_string(r.pictures++) + ".bmp");
  run_take_picture(draft.c_str(), whole_window);
  r.wanted.push_back({draft, path, for_menu, SDL_GetTicks()});
}

void FinishPictures()
{
  for (auto it = r.wanted.begin(); it != r.wanted.end();)
  {
    int taken = run_picture_taken(it->draft.c_str());
    if (!taken && SDL_GetTicks() - it->since > 5000) taken = -1;
    if (!taken)
    {
      ++it;
      continue;
    }
    SDL_Surface* picture = taken > 0 ? SDL_LoadBMP(it->draft.c_str()) : nullptr;
    SDL_Surface* plain = picture ? SDL_ConvertSurface(picture, SDL_PIXELFORMAT_RGB24) : nullptr;
    const bool worked = plain && SDL_SavePNG(plain, it->path.c_str());
    SDL_DestroySurface(plain);
    SDL_DestroySurface(picture);
    unlink(it->draft.c_str());
    if (!worked) Log("error no picture written to %s", it->path.c_str());
    if (it->for_menu) pogue_overlay_screenshot_result(r.overlay, worked);
    it = r.wanted.erase(it);
  }
}

void Screenshot()
{
  const char* folder = SDL_GetUserFolder(SDL_FOLDER_SCREENSHOTS);
  if (!folder) folder = SDL_GetUserFolder(SDL_FOLDER_PICTURES);
  const fs::path in = folder ? fs::path(folder) : r.data / "screenshots";
  std::error_code error;
  fs::create_directories(in, error);
  char time[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(time, sizeof time, " %Y-%m-%d %H-%M-%S", std::localtime(&now));
  std::string name = r.name.substr(0, 200);
  while (!ValidUtf8(name)) name.pop_back();
  for (char& c : name)
    if (c == '/' || uint8_t(c) < ' ') c = '_';
  if (name.empty() || name[0] == '.') name = "Xbox" + name;
  fs::path path = in / (name + time + ".png");
  for (int i = 2; fs::exists(path, error); ++i) path = in / (name + time + " " + std::to_string(i) + ".png");
  TakePicture(path, false, true);
}

bool PadsOpen()
{
  int count = 0;
  SDL_JoystickID* ids = SDL_GetJoysticks(&count);
  const bool open = ids && std::any_of(ids, ids + count, [](SDL_JoystickID id) { return SDL_GetJoystickFromID(id) != nullptr; });
  SDL_free(ids);
  return open;
}

// Until there is an event, for `most` milliseconds. With an open controller SDL's own wait looks at it a thousand times a second
void WaitWithPads(int most)
{
  const uint64_t until = SDL_GetTicks() + uint64_t(most);
  for (uint64_t now = SDL_GetTicks(); now < until; now = SDL_GetTicks())
  {
    SDL_Delay(Uint32(std::min<uint64_t>(until - now, 8)));
    SDL_PumpEvents();
    if (SDL_HasEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST)) return;
  }
}

// ---- the menu and the window

// The menu pauses the game, but not one played with other consoles: they don't wait, and would drop this one. A match may be
// quiet for a while, as between two maps, and one paused then would stay quiet, so it has to be over for longer than that
void Pause()
{
  const uint64_t now = SDL_GetTicks();
  if (run_linked())
  {
    if (!r.linked_at) Log("playing with other consoles");
    r.linked_at = now;
  }
  else if (r.linked_at && now - r.linked_at > LONGEST_QUIET)
  {
    Log("no longer playing with other consoles");
    r.linked_at = 0;
  }
  const bool pause = r.menu_pauses && !r.linked_at;
  if (pause == r.paused) return;
  r.paused = pause;
  run_set_paused(pause);
}

void DoActions()
{
  PogueOverlayAction action;
  while (r.running && pogue_overlay_sdl3_next_action(r.helper, &action))
  {
    switch (action.type)
    {
      case POGUE_OVERLAY_MENU_OPENED: input::LetGo(); break;
      case POGUE_OVERLAY_MENU_CLOSED: input::TakeUp(); break;
      case POGUE_OVERLAY_SET_PAUSED:
        r.menu_pauses = action.a;
        Pause();
        break;
      case POGUE_OVERLAY_SAVE_STATE: SaveState(action.a, true); break;
      case POGUE_OVERLAY_LOAD_STATE: pogue_overlay_state_result(r.overlay, LoadState(action.a)); break;
      case POGUE_OVERLAY_SET_VOLUME: SetVolume(action.a); break;
      case POGUE_OVERLAY_SCREENSHOT: Screenshot(); break;
      case POGUE_OVERLAY_QUIT: r.running = false; break;
      default: break;
    }
  }
}

void DoEvent(const SDL_Event& event)
{
  // Controllers come and go whether or not the menu is open
  const bool device = event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED;
  if (device) input::Event(event);
  if (!input::IsForUs(event)) return;
  if (event.type == SDL_EVENT_MOUSE_MOTION)
  {
    r.mouse_at = SDL_GetTicks();
    if (r.mouse_hidden) SDL_ShowCursor(), r.mouse_hidden = false;
  }
  if (event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) r.looked_at_display = 0;
  if (event.type == SDL_EVENT_KEY_DOWN && (event.key.scancode == SDL_SCANCODE_F11 ||
                                           (event.key.scancode == SDL_SCANCODE_RETURN && event.key.mod & SDL_KMOD_ALT)))
  {
    if (!event.key.repeat && !Parent()) SDL_SetWindowFullscreen(r.window, !(SDL_GetWindowFlags(r.window) & SDL_WINDOW_FULLSCREEN));
    return;
  }
  if (pogue_overlay_sdl3_event(r.helper, &event)) return;
  if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) r.running = false;
  if (!device) input::Event(event);
}

void GivePads()
{
  const unsigned players = input::Players();
  if (players != r.players) run_set_players(r.players = players);
  for (int player = 0; player < 4; ++player)
  {
    const Pad pad = input::State(player);
    run_set_pad(player, &pad);
    uint16_t strong = 0, weak = 0;
    if (!r.paused && !pogue_overlay_has_input(r.overlay) && run_state() == RUN_GOING) run_rumble(player, &strong, &weak);
    input::Rumble(player, strong, weak);
  }
}

void Upload(Layer& layer, const PogueOverlayLayer& from, int x, int y, int width, int height)
{
  r.turned.resize(size_t(width) * height);
  uint32_t* out = r.turned.data();
  for (int row = 0; row < height; ++row)
  {
    const uint32_t* in = from.pixels + size_t(y + row) * from.pixel_width + x;
    for (int i = 0; i < width; ++i, ++out) *out = (in[i] & 0xFF00FF00) | (in[i] >> 16 & 0xFF) | (in[i] & 0xFF) << 16;
  }
  run_picture_put(layer.picture, x, y, width, height, r.turned.data(), width * 4);
}

// A ring of dots, turning, where the picture will be
uint32_t DrawLoading(RunVertex* v)
{
  constexpr int SIZE = 96, DOTS = 10;
  static uint32_t picture;
  static uint64_t turn;
  static std::vector<uint32_t> pixels(SIZE * SIZE);
  if (!picture) picture = run_picture_new(SIZE, SIZE), turn = 0;
  if (!picture) return 0;
  const uint64_t now = SDL_GetTicks() / 90;
  if (now != turn)
  {
    turn = now;
    for (int y = 0; y < SIZE; ++y) for (int x = 0; x < SIZE; ++x)
    {
      float light = 0, shade = 0;
      for (int dot = 0; dot < DOTS; ++dot)
      {
        const float angle = float(dot) * 6.2831853f / DOTS, away = std::hypot(float(x) + 0.5f - SIZE / 2.0f - 33 * std::cos(angle), float(y) + 0.5f - SIZE / 2.0f - 33 * std::sin(angle));
        const float bright = 0.2f + 0.8f * float((dot + DOTS - int(now % DOTS)) % DOTS) / (DOTS - 1);
        light = std::max(light, std::clamp(6.5f - away, 0.0f, 1.0f) * bright);
        shade = std::max(shade, std::clamp((10.0f - away) / 4, 0.0f, 1.0f) * 0.5f);
      }
      const uint32_t white = uint32_t(light * 255), cover = uint32_t((light + shade * (1 - light)) * 255);
      pixels[size_t(y * SIZE + x)] = white * 0x010101u | cover << 24;
    }
    run_picture_put(picture, 0, 0, SIZE, SIZE, pixels.data(), SIZE * 4);
  }
  int left, top, width, height;
  pogue_overlay_picture_rect(r.overlay, &left, &top, &width, &height);
  const float size = std::max(48.0f, float(height) / 12), x = float(left) + (float(width) - size) / 2, y = float(top) + (float(height) - size) / 2;
  v[0] = {x, y, 0, 0, ~0u}, v[1] = {x + size, y, 1, 0, ~0u}, v[2] = {x, y + size, 0, 1, ~0u};
  v[3] = v[2], v[4] = v[1], v[5] = {x + size, y + size, 1, 1, ~0u};
  return picture;
}

void DrawOverlay()
{
  PogueOverlayLayer layers[POGUE_OVERLAY_LAYER_COUNT];
  const int count = pogue_overlay_layers(r.overlay, layers);
  RunVertex vertices[(POGUE_OVERLAY_LAYER_COUNT + 1) * 6];
  uint32_t pictures[POGUE_OVERLAY_LAYER_COUNT + 1];
  int drawn = 0;
  if (r.starting && SDL_GetTicks() - r.starting > SHOW_LOADING)
    if (const uint32_t picture = DrawLoading(vertices)) pictures[drawn++] = picture;
  for (int i = 0; i < count; ++i)
  {
    const PogueOverlayLayer& from = layers[i];
    Layer& layer = r.layers[from.id];
    if (!layer.picture || layer.generation != from.generation)
    {
      if (layer.picture) run_picture_free(layer.picture);
      layer.picture = run_picture_new(from.pixel_width, from.pixel_height);
      layer.generation = from.generation;
      if (layer.picture) Upload(layer, from, 0, 0, from.pixel_width, from.pixel_height);
    }
    else if (from.changed_width > 0) Upload(layer, from, from.changed_x, from.changed_y, from.changed_width, from.changed_height);
    if (!layer.picture) continue;
    const uint32_t part = uint32_t(std::clamp(from.opacity, 0.0f, 1.0f) * 255 + 0.5f), rgba = part * 0x01010101u;
    const float left = float(from.x), top = float(from.y), right = left + float(from.width), bottom = top + float(from.height);
    RunVertex* v = vertices + drawn * 6;
    v[0] = {left, top, 0, 0, rgba}, v[1] = {right, top, 1, 0, rgba}, v[2] = {left, bottom, 0, 1, rgba};
    v[3] = v[2], v[4] = v[1], v[5] = {right, bottom, 1, 1, rgba};
    pictures[drawn++] = layer.picture;
  }
  run_draw_over(vertices, pictures, drawn);
}

int s_lock = -1; // the data folder's lock

void Unlock()
{
  if (s_lock >= 0) flock(s_lock, LOCK_UN);
}

// What the process leaves is cleared away by its last thread: gigabytes of the console's memory, and the graphics driver's
// files. That would be one of xbased's, whose low priority can't be raised again: on a busy computer it took 14 seconds. So
// there is a process beside this one with the same memory and files, of normal priority, that ends after it
[[noreturn]] void LeaveNow(int status)
{
  static std::atomic<bool> leaving{false};
  if (leaving.exchange(true)) _exit(status); // another thread is at it, and stuck there
  alignas(16) static char stack[16384];
  static pollfd self;
  Unlock();
  run_finish_log(500);
  self = {int(syscall(SYS_pidfd_open, getpid(), 0)), POLLIN, 0};
  const auto wait = [](void*) {
    for (const int pipe : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) close(pipe); // whoever reads them waits for their end
    return poll(&self, 1, 20000) < 0 ? 1 : 0;
  };
  if (self.fd >= 0) clone(wait, stack + sizeof stack, CLONE_VM | CLONE_FILES, nullptr);
  _exit(status);
}

[[noreturn]] void Leave(int status)
{
  std::fflush(nullptr);
  LeaveNow(status);
}

// ---- one run after another

// How far the run's end has got. It stands still when no step of it and no shader is done for long
struct RunsEnd
{
  const char* step = nullptr;
  const char* slowest = nullptr;
  unsigned made = 0;
  bool building = false;
  uint64_t since = SDL_GetTicks(), step_since = since, longest = 0;

  static const char* Name(const char* step) { return step ? step : "the processor"; }
  void StepDone()
  {
    if (const uint64_t took = SDL_GetTicks() - step_since; took >= longest) longest = took, slowest = Name(step);
    step_since = SDL_GetTicks();
  }
  bool StandsStill()
  {
    const char* const step_now = run_stop_step();
    unsigned made_now = 0;
    building = run_stop_builds(&made_now);
    if (step_now != step) StepDone(), since = SDL_GetTicks();
    if (made_now != made) since = SDL_GetTicks();
    step = step_now, made = made_now;
    return SDL_GetTicks() - since > uint64_t(building ? LONGEST_BUILD : s_longest_change) * 1000;
  }
  [[noreturn]] void GiveUp() const
  {
    Log("error the run doesn't end: %s%s", Name(step), building ? ", while a shader is made" : "");
    r.error_code = "not-responding", r.error = building ? "the graphics driver stopped responding" : "the game stopped responding";
    Fail(r.error_code.c_str(), r.error);
    Leave(1);
  }
};

// Off the screen at once: SDL only gets the request ready on Wayland, and what is sent goes out with a round trip. That also
// has the desktop done with the window's last pictures before the process ends (LetWindowGo waits for it): the graphics
// driver's part of the window can't be taken away in the right order while xbased's threads are there
std::atomic<bool> s_window_gone;
void HideWindow()
{
  static bool hidden = false;
  if (!r.window || std::exchange(hidden, true)) return;
  SDL_HideWindow(r.window);
  const char* driver = SDL_GetCurrentVideoDriver();
  if (!driver || std::strcmp(driver, "wayland"))
  {
    SDL_SyncWindow(r.window);
    s_window_gone = true;
    return;
  }
  void* display = SDL_GetPointerProperty(SDL_GetWindowProperties(r.window), SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
  SDL_SharedObject* library = display ? SDL_LoadObject("libwayland-client.so.0") : nullptr;
  const auto ask = library ? reinterpret_cast<int (*)(void*)>(SDL_LoadFunction(library, "wl_display_roundtrip")) : nullptr;
  if (ask) std::thread([=] { ask(display), s_window_gone = true; }).detach();
  else s_window_gone = true;
}

void LetWindowGo()
{
  HideWindow();
  for (int i = 0; r.window && i < 100 && !s_window_gone; ++i) SDL_Delay(10);
}

// xbased leaves threads that wait for its next run, so the process ends without taking anything apart
[[noreturn]] void End(int status)
{
  input::Close();
  LetWindowGo();
  Leave(status);
}

// Some games leave hundreds of megabytes. They can be started again meanwhile, and a disk too slow for it isn't waited for:
// the game copies them from the disc again
void KeepCacheDrives()
{
  constexpr int AT_MOST = 8000; // (watch.cpp ends the program by force after 12 seconds)
  Unlock();
  const uint64_t start = SDL_GetTicks();
  const bool kept = run_keep_cache_drives(AT_MOST);
  if (const int took = int(SDL_GetTicks() - start); !kept || took >= 100) Log("the cache drives are %s after %d ms", kept ? "kept" : "not kept", took);
}

// The program ends with the game: what has to be kept is finished, and nothing else is waited for (watch.h)
std::atomic<bool> s_failed; // with r.error
[[noreturn]] void Quit()
{
  s_failed = !r.error.empty();
  watch::End();
  Log(s_told_to_end ? "told to end" : "ending");
  HideWindow();
  if (s_phase.exchange(ENDING) == ENDING)
    for (;;) pause(); // without this thread, which was stuck
  FinishSaving();
  s_over = r.error.empty();
  run_quit();
  KeepCacheDrives();
  Log("ended after %d s", int(SDL_GetTicks() / 1000));
  if (!r.error.empty()) Fail(r.error_code.c_str(), r.error);
  End(r.error.empty() ? 0 : 1);
}

// The same without the window's thread, and without what that may hold: the window and the menu
void QuitWithoutWindow()
{
  int phase = s_phase;
  while (phase != ENDING)
  {
    // (while a run is made or taken apart it can't be ended)
    if (phase != GOING && !(phase == STOPPING && run_halted())) SDL_Delay(5), phase = s_phase;
    else if (s_phase.compare_exchange_strong(phase, ENDING))
    {
      while (r.saves) SDL_Delay(5);
      run_quit();
      KeepCacheDrives();
      Log("ended after %d s, without the window's thread", int(SDL_GetTicks() / 1000));
      if (s_failed) Fail(r.error_code.c_str(), r.error), std::fflush(stdout);
      LeaveNow(s_failed ? 1 : 0);
    }
  }
}

// The driver crashed where it should have said that the card is lost: the same is done as if it had. The window's thread may be
// stuck in the driver too, and then the game is ended without it
void WaitForDriver()
{
  while (sem_wait(&s_driver_crashed)) {}
  Log("error the graphics driver crashed: the card is taken as lost");
  std::thread(run_lose_graphics).detach(); // (it may need a lock of the thread that crashed)
  for (int i = 0; i < 100 && s_phase != ENDING; ++i) SDL_Delay(10);
  if (s_phase == ENDING || watch::Ending()) return;
  r.error_code = "graphics-lost", r.error = "the graphics card stopped working";
  s_failed = true;
  watch::End();
}

void QuitByForce(long most)
{
  Log("error the program's end isn't waited for: %s%s", RunsEnd::Name(run_stop_step()), s_phase == ENDING ? "" : ", with the window's thread stuck");
  static std::atomic<bool> said{false};
  // (on threads of their own: what is stuck may hold what they need)
  std::thread([] {
    if (s_failed) Fail(r.error_code.c_str(), r.error), std::fflush(stdout);
    said = true;
  }).detach();
  if (!run_finish_files(int(most))) Log("error the game's files aren't all written");
  for (int i = 0; i < 50 && !said; ++i) SDL_Delay(10);
  LeaveNow(s_failed ? 1 : 0);
}

// The window's thread is stuck, and what the player did waits to be dealt with: whether the end is wanted
bool WantsOut(uint64_t stuck)
{
  constexpr uint64_t FROZEN = 10'000; // no disk or driver takes that long, so the menu won't open any more
  constexpr uint64_t FOR_MENU = 2'500;
  constexpr float BAR = 32, BUTTON = 46; // the title bar's, before its scale
  static SDL_Event events[256];
  if (SDL_HasEvent(SDL_EVENT_QUIT) || SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED)) return true;
  const auto waiting = [](Uint32 first, Uint32 last) { return std::max(0, SDL_PeepEvents(events, int(std::size(events)), SDL_PEEKEVENT, first, last)); };
  int width, height;
  SDL_GetWindowSizeInPixels(r.window, &width, &height);
  const float density = SDL_GetWindowPixelDensity(r.window), bar = float(pogue_overlay_bar_height(r.overlay));
  for (int i = 0, count = waiting(SDL_EVENT_MOUSE_BUTTON_UP, SDL_EVENT_MOUSE_BUTTON_UP); i < count; ++i)
  {
    const SDL_MouseButtonEvent& button = events[i].button;
    const float x = button.x * density, y = button.y * density;
    if (input::IsForUs(events[i]) && button.button == SDL_BUTTON_LEFT && x >= float(width) - bar * BUTTON / BAR &&
        pogue_overlay_spot(r.overlay, x, y) == POGUE_OVERLAY_SPOT_BUTTON)
      return true;
  }
  if (stuck < FROZEN) return false;
  // What opens the menu, where quitting is
  const uint64_t now = SDL_GetTicksNS();
  const auto waited = [now](uint64_t at) { return now >= at + FOR_MENU * 1'000'000; };
  for (int i = 0, count = waiting(SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_DOWN); i < count; ++i)
    if (input::IsForUs(events[i]) && events[i].key.scancode == SDL_SCANCODE_ESCAPE && events[i].key.mod & SDL_KMOD_SHIFT && waited(events[i].key.timestamp)) return true;
  std::map<SDL_JoystickID, unsigned> held;
  for (int i = 0, count = waiting(SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP); i < count; ++i)
  {
    const SDL_GamepadButtonEvent& button = events[i].gbutton;
    if (!input::IsForUs(events[i])) continue;
    const unsigned bit = button.button == SDL_GAMEPAD_BUTTON_BACK ? 1 : button.button == SDL_GAMEPAD_BUTTON_EAST ? 2 : 0;
    unsigned& now_held = held[button.which];
    now_held = button.down ? now_held | bit : now_held & ~bit;
    if (now_held == 3 && waited(button.timestamp)) return true;
  }
  return false;
}

void WatchTheEnd()
{
  watch::Asks asks{};
  asks.writes = [] { return run_writes(); };
  asks.step = [] {
    return uint64_t(uintptr_t(run_stop_step())) * 8 + (run_halted() ? 4 : 0) + (r.saves ? 2 : 0) + (s_phase == ENDING ? 1 : 0);
  };
  asks.take_over = QuitWithoutWindow;
  asks.at_it = [] { return s_phase == ENDING; };
  asks.force = QuitByForce;
  asks.wants_out = WantsOut;
  watch::Start(asks);
}

// Shows what is new; meanwhile the window's events are looked at if this gets stuck
bool s_frozen = false; // for tests: it is stuck
bool Present()
{
  const watch::Away away;
  while (s_frozen) SDL_Delay(100);
  return run_present();
}

// Ends the run, for another to come. Shaders that the graphics driver is still making, for minutes at worst, are the next
// run's, and the window goes on meanwhile
void StopRun(bool relaunch)
{
  FinishSaving();
  Enter(STOPPING, GOING);
  std::atomic<bool> done{false};
  RunsEnd end;
  std::thread stop([&done, relaunch] { watch::NameThread(), run_stop_wait(relaunch), done = true; });
  for (bool told = false; !done;)
  {
    SDL_PumpEvents();
    if (!told && (s_told_to_end || SDL_HasEvent(SDL_EVENT_QUIT) || SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED))) told = true, watch::End();
    if (told)
    {
      HideWindow();
      if (run_halted()) Quit();
      SDL_Delay(5);
      continue;
    }
    if (end.StandsStill()) end.GiveUp();
    DrawOverlay();
    if (!Present()) SDL_Delay(8);
  }
  stop.join();
  Enter(CHANGING, STOPPING);
  done = false;
  std::thread watch([&done, &end] {
    for (; !done; SDL_Delay(5))
      if (end.StandsStill()) end.GiveUp();
  });
  run_stop_end(relaunch);
  done = true;
  watch.join();
  end.StepDone();
  Log("the run ended, longest in %s (%d ms)", end.slowest, int(end.longest));
}

bool LoadState(int slot)
{
  FinishSaving();
  const std::string path = StateFile(slot).string();
  if (const char* wrong = run_state_unfit(path.c_str()))
  {
    Log("error state %d: %s", slot + 1, wrong);
    return false;
  }
  Log("state %d: loading", slot + 1);
  const uint64_t start = SDL_GetTicks();
  r.starting = start;
  StopRun(false);
  const uint64_t stopped = SDL_GetTicks();
  r.running = StartRun(path.c_str(), false);
  Log("state %d: the run before it ended in %d ms", slot + 1, int(stopped - start));
  return r.running;
}

void LookAtWindow()
{
  int width = 0, height = 0, x, y, picture_width, picture_height;
  SDL_GetWindowSizeInPixels(r.window, &width, &height);
  pogue_overlay_picture_rect(r.overlay, &x, &y, &picture_width, &picture_height);
  const bool hidden = SDL_GetWindowFlags(r.window) & SDL_WINDOW_MINIMIZED;
  run_set_window(r.window, hidden ? 0 : width, height, y);
  if (r.looked_at_display && SDL_GetTicks() - r.looked_at_display < 2000) return;
  r.looked_at_display = SDL_GetTicks();
  const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(r.window));
  uint64_t period = 0;
  if (mode && mode->refresh_rate_numerator > 0) period = 1'000'000'000ull * uint64_t(mode->refresh_rate_denominator) / uint64_t(mode->refresh_rate_numerator);
  else if (mode && mode->refresh_rate > 0) period = uint64_t(1e9 / mode->refresh_rate);
  run_set_refresh(period >= 2'000'000 && period <= 50'000'000 ? period : 0);
}

// The run ended by itself, or something is wrong with it
void FollowRun()
{
  const int state = run_state();
  if (!r.started && state == RUN_GOING) r.started = SDL_GetTicks();
  if (!r.shown && run_frames())
  {
    r.shown = true;
    Log("first picture after %d ms", int(SDL_GetTicks()));
  }
  if (r.starting && state == RUN_GOING && run_frames() > r.frames_before)
  {
    if (SDL_GetTicks() - r.starting > SHOW_LOADING) Log("loading was shown for %d ms", int(SDL_GetTicks() - r.starting - SHOW_LOADING));
    r.starting = 0;
  }
  Pause();
  if (state == RUN_GOING && r.paused != r.muted) run_set_paused(r.muted = r.paused);
  if (state != RUN_OVER && !run_trouble()) return;
  const char* trouble = run_trouble();
  const int ending = run_ending();
  if (trouble) Log("error the game ended: %s", trouble);
  switch (ending)
  {
    case RUN_RELAUNCH:
      Log("the game starts another of its programs");
      StopRun(true);
      r.running = StartRun(nullptr, true);
      return;
    case RUN_QUIT: Log("the game quit"); break;
    case RUN_CANT_START: r.error_code = "cant-start", r.error = "the game could not be started"; break;
    case RUN_NO_GRAPHICS: r.error_code = "no-graphics", r.error = "the graphics card or the sound could not be used"; break;
    case RUN_GRAPHICS_LOST: r.error_code = "graphics-lost", r.error = "the graphics card stopped working"; break;
    case RUN_BAD_STATE: r.error_code = "bad-state", r.error = "the saved state could not be loaded"; break;
    default: r.error_code = "crashed", r.error = "the game crashed"; break;
  }
  r.running = false;
}

int s_stops_count = 0; // milliseconds of each stop of the whole program that a script's time goes on by

void DoScript(const std::vector<std::string>& words)
{
  const std::string &what = words[0], &value = words.size() > 1 ? words[1] : what;
  const int number = std::atoi(value.c_str());
  if (what == "quit") r.running = false;
  else if (what == "shot") TakePicture(value, false, false);
  else if (what == "window") TakePicture(value, true, false);
  else if (what == "size" && words.size() > 2) SDL_SetWindowSize(r.window, number, std::atoi(words[2].c_str()));
  else if (what == "fullscreen") SDL_SetWindowFullscreen(r.window, value == "on");
  else if (what == "close")
  {
    SDL_Event event{};
    event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    event.window.windowID = SDL_GetWindowID(r.window);
    SDL_PushEvent(&event);
  }
  else if (what == "save") SaveState(number - 1, false);
  else if (what == "load") LoadState(number - 1);
  else if (what == "slow") run_slow_shaders(number);
  else if (what == "stick") run_get_stuck(), Log("script: stuck");
  else if (what == "lose" && value == "surface") run_lose_surface(), Log("script: the surface is lost");
  else if (what == "lose") value == "crash" ? run_crash_driver() : run_lose_graphics(), Log("script: the card is lost");
  else if (what == "freeze") s_frozen = true, Log("script: frozen");
  else if (what == "crawl") s_stops_count = 100;
  else if (what == "patience") s_longest_change = number;
  else if (what == "menu") pogue_overlay_open(r.overlay);
  else if (what == "crash") std::abort();
  else if (what == "term") raise(SIGTERM);
  else if (what == "held")
  {
    for (int player = 0; player < 4; ++player)
    {
      const Pad pad = input::State(player);
      unsigned analogues = 0;
      for (int i = 0; i < PAD_ANALOGUES; ++i) analogues |= unsigned(pad.analogue[i] != 0) << i;
      if (pad.buttons | analogues) Log("held %s: player %d, %#x %#x", value.c_str(), player + 1, pad.buttons, analogues);
    }
    Log("held %s: menu %s", value.c_str(), pogue_overlay_has_input(r.overlay) ? "open" : "closed");
  }
  else if (what == "shake") input::Rumble(number - 1, 0x8000, 0x4000);
  else if (what == "report")
  {
    long pages = 0, resident = 0;
    if (FILE* file = std::fopen("/proc/self/statm", "r"))
    {
      if (std::fscanf(file, "%ld %ld", &pages, &resident) != 2) resident = 0;
      std::fclose(file);
    }
    static uint64_t frames, at;
    const uint64_t now = SDL_GetTicks(), shown = run_frames();
    uint32_t asked, gaps;
    run_sound(&asked, &gaps);
    Log("report: %.1f frames a second now, %.1f since the last report; sound: %u gaps in %u; %ld MiB", double(run_fps()),
        at && now > at ? double(shown - frames) * 1000 / double(now - at) : 0, gaps, asked, resident * (sysconf(_SC_PAGESIZE) / 1024) / 1024);
    frames = shown, at = now;
  }
  else Log("error script: %s?", what.c_str());
}

void Loop()
{
  while (r.running && !s_told_to_end)
  {
    if (script::Active() && r.started)
    {
      // A stop of the whole program, as when a state is loaded, isn't the game's time
      static uint64_t before = r.started;
      const uint64_t now = SDL_GetTicks();
      if (now - before > 250)
      {
        r.started += now - before - s_stops_count;
        Log("script: nothing for %d ms, at turn %ld", int(now - before), long((now - r.started) * 60 / 1000));
      }
      before = now;
      script::Run(long((SDL_GetTicks() - r.started) * 60 / 1000), DoScript);
    }
    SDL_Event event;
    if (r.paused && r.running && !r.saving.joinable() && r.wanted.empty())
    {
      // Nothing moves but the menu
      const int32_t change = pogue_overlay_next_change(r.overlay);
      const int wait = script::Active() ? 15 : change < 0 ? 100 : std::clamp(change, 1, 100);
      if (PadsOpen()) WaitWithPads(wait);
      else if (SDL_WaitEventTimeout(&event, wait)) DoEvent(event);
    }
    while (SDL_PollEvent(&event)) DoEvent(event);
    pogue_overlay_sdl3_update(r.helper);
    if (r.saved.exchange(false)) FinishSaving();
    FinishPictures();
    if (r.running) DoActions();
    if (r.running) FollowRun();
    if (!r.running) break;
    nickname_update(run_linked());
    if (!r.mouse_hidden && !pogue_overlay_has_input(r.overlay) && SDL_GetTicks() - r.mouse_at > MOUSE_IDLE)
      SDL_HideCursor(), r.mouse_hidden = true;
    GivePads();
    LookAtWindow();
    DrawOverlay();
    if (!Present()) SDL_Delay(8);
  }
}

void MakeOverlay(const Launch& launch)
{
  PogueOverlaySettings settings;
  pogue_overlay_settings_init(&settings);
  if (!launch.title.empty() || !settings.title) settings.title = r.name.c_str();
  else r.name = settings.title;
  if (Parent()) settings.bar = false;
  settings.log = [](void*, const char* line) { Log("menu: %s", line); };
  r.overlay = pogue_overlay_new(&settings);
}

// What the desktop knows the window by: POGUE_OVERLAY_APP_ID, the name of the game's own desktop entry, else "pogue-game".
// Not Pogue's own, as its entry's picture would then stand for every game
const char* AppId()
{
  const char* given = std::getenv("POGUE_OVERLAY_APP_ID");
  const size_t length = given ? std::strlen(given) : 0;
  const auto fine = [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-' || c == '_'; };
  const bool fits = length && length <= 200 && std::all_of(given, given + length, fine);
  return fits ? given : "pogue-game";
}

// The icon the launcher gives, else the game's own
void SetIcon()
{
  const char* path = std::getenv("POGUE_OVERLAY_ICON");
  SDL_Surface* icon = path && *path ? SDL_LoadPNG(path) : nullptr;
  if (!icon && !r.game.icon.empty())
  {
    pogue_overlay_set_icon(r.overlay, r.game.icon_width, r.game.icon_height, r.game.icon.data());
    icon = SDL_CreateSurfaceFrom(r.game.icon_width, r.game.icon_height, SDL_PIXELFORMAT_RGBA32, r.game.icon.data(), r.game.icon_width * 4);
  }
  if (icon) SDL_SetWindowIcon(r.window, icon);
  SDL_DestroySurface(icon);
}

// 4:3, as large as fits on the display with room to spare
void WindowSize(int* width, int* height)
{
  *width = 1280, *height = 960;
  SDL_Rect area;
  if (!SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &area)) return;
  const int most = std::min(area.h * 85 / 100, area.w * 85 / 100 * 3 / 4);
  if (most < *height) *height = std::max(most, 240), *width = *height * 4 / 3;
}

// What Xlib says of an error; by itself it would end the program at the first
struct WindowError
{
  int type;
  void* display;
  unsigned long id, serial;
  unsigned char code, request, minor;
};
std::atomic<unsigned long> s_inside_as; // our window's number, in another program's
std::atomic<bool> s_not_put_in;

int WindowFailed(void*, WindowError* error)
{
  constexpr int BAD_WINDOW = 3, BAD_DRAWABLE = 9;
  const unsigned long ours = s_inside_as;
  if (!ours) s_not_put_in = true;
  // The other program is gone, and our window with it: the game ends as if it was told to
  else if (error->id == ours && (error->code == BAD_WINDOW || error->code == BAD_DRAWABLE)) ToldToEnd();
  return 0;
}

struct WindowGone // Xlib's XDestroyWindowEvent
{
  int type;
  unsigned long serial;
  int sent;
  void* display;
  unsigned long told, window;
};

// Drawing into a window that is gone needn't fail
bool WindowEvent(void*, XEvent* event)
{
  constexpr int DESTROY_NOTIFY = 17;
  const auto* gone = reinterpret_cast<const WindowGone*>(event);
  if (gone->type == DESTROY_NOTIFY && gone->window == s_inside_as) ToldToEnd();
  return true;
}

// Puts our window into it before it is ever seen. That program decides from then on where it is and how large
bool EnterParent()
{
  using Id = unsigned long;
  char* end = nullptr;
  const Id parent = std::strtoul(Parent(), &end, 10);
  if (!parent || *end) return SDL_SetError("POGUE_WINDOW_PARENT isn't a window's number: %s", Parent());
  const SDL_PropertiesID all = SDL_GetWindowProperties(r.window);
  void* display = SDL_GetPointerProperty(all, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
  const Id window = Id(SDL_GetNumberProperty(all, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
  if (!display) return SDL_SetError("POGUE_WINDOW_PARENT is for X11 only");
  SDL_SharedObject* library = SDL_LoadObject("libX11.so.6"); // (SDL has it open too)
  const auto find = [&](const char* name) { return library ? SDL_LoadFunction(library, name) : nullptr; };
  using Handler = int (*)(void*, WindowError*);
  const auto handle = reinterpret_cast<Handler (*)(Handler)>(find("XSetErrorHandler"));
  const auto measure = reinterpret_cast<int (*)(void*, Id, Id*, int*, int*, unsigned*, unsigned*, unsigned*, unsigned*)>(find("XGetGeometry"));
  const auto move = reinterpret_cast<int (*)(void*, Id, Id, int, int)>(find("XReparentWindow"));
  const auto sync = reinterpret_cast<int (*)(void*, int)>(find("XSync"));
  if (!handle || !measure || !move || !sync) return SDL_SetError("libX11.so.6 can't be used");
  sync(display, 0);
  handle(WindowFailed);
  Id root;
  int x, y;
  unsigned width, height, border, depth;
  if (!measure(display, parent, &root, &x, &y, &width, &height, &border, &depth)) s_not_put_in = true;
  else move(display, window, parent, 0, 0);
  sync(display, 0);
  if (s_not_put_in) return SDL_SetError("there is no window %lu to be in", parent);
  s_inside_as = window;
  SDL_SetX11EventHook(WindowEvent, nullptr);
  // Its size, which the resolution goes by, is only known once it is there
  SDL_ShowWindow(r.window);
  SDL_SyncWindow(r.window);
  SDL_GetWindowSizeInPixels(r.window, &x, &y);
  Log("window: in %lu, %dx%d", parent, x, y);
  return true;
}

bool MakeWindow(bool windowed)
{
  const bool inside = Parent();
  int width, height;
  WindowSize(&width, &height);
  SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN |
                          pogue_overlay_sdl3_window_flags(r.overlay);
  if (inside) flags |= SDL_WINDOW_BORDERLESS;
  else if (!windowed) flags |= SDL_WINDOW_FULLSCREEN;
  r.window = SDL_CreateWindow(r.name.c_str(), width, height, flags);
  if (!r.window) return false;
  if (inside && !EnterParent()) return false;
  if (!inside) SDL_SetWindowMinimumSize(r.window, 320, 240);
  r.helper = pogue_overlay_sdl3_attach(r.overlay, r.window);
  input::Share(r.helper);
  if (windowed && !inside) pogue_overlay_sdl3_set_picture_size(r.helper, width, height);
  SetIcon();
  return true;
}

bool Lock(const fs::path& path)
{
  s_lock = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
  return s_lock >= 0 && flock(s_lock, LOCK_EX | LOCK_NB) == 0;
}

// Earlier versions had the cache drives in folders
void RemoveOldCacheDrives(const fs::path& hard_disk)
{
  std::error_code error;
  for (int i = 3; i <= 5; ++i)
  {
    fs::remove_all(hard_disk / ("Partition" + std::to_string(i)), error);
    fs::remove(hard_disk / ("raw-partition" + std::to_string(i) + ".bin"), error);
  }
}

// Shaders made by another version may not be right for this one
void ClearOldShaders(const fs::path& folder)
{
  const std::string now = XBOX_POGUE_VERSION;
  const auto then = ReadFile(folder / "version", 256);
  if (then && std::string(then->begin(), then->end()) == now) return;
  std::error_code error;
  fs::remove_all(folder, error);
  fs::create_directories(folder, error);
  WriteFile(folder / "version", now.data(), now.size());
}

} // namespace

int Play(const Launch& launch)
{
  run_set_log(nullptr);
  Problem problem;
  const std::vector<Game> games = FindGames(launch.path, &problem);
  if (games.empty()) return Fail(problem.code.c_str(), problem.message);
  if (games.size() > 1) return Fail("several-games", "there are several games in " + launch.path + ": info gives the path of each");
  if (const char* lacks = run_unfit()) return Fail("processor", lacks);
  if (!script::Read()) return Fail("bad-script", "XBOX_POGUE_SCRIPT can't be read");
  r.game = games[0];
  if (std::string wrong; !ChoosePatches(r.game, launch.patches, &r.patches, &wrong))
    return Fail("bad-patch", "this game has no patch called " + wrong);
  r.data = DataFolder();
  r.hard_disk = r.data / "hdd";
  r.states = r.data / "states" / r.game.Key();
  const fs::path shaders = r.data / "shaders";
  std::error_code error;
  bool good = true;
  for (const fs::path& folder : {r.data, r.states, shaders, PatchFolder()}) fs::create_directories(folder, error), good = good && !access(folder.c_str(), W_OK);
  for (int i = 0; i <= 2; ++i)
  {
    const fs::path folder = r.hard_disk / ("Partition" + std::to_string(i));
    fs::create_directories(folder, error), good = good && !access(folder.c_str(), W_OK);
  }
  if (!good) return Fail("data-folder", "can't write to " + r.data.string());
  if (!Lock(r.data / "lock")) return Fail("already-running", "an Xbox game is running already");
  StartLog();
  r.log = fdopen(dup(LogFile()), "a");
  if (r.log) std::setvbuf(r.log, nullptr, _IOLBF, 4096);
  run_set_log(r.log);
  Log("xbox-pogue %s: %s, %s", XBOX_POGUE_VERSION, r.game.Key().c_str(), r.game.name.c_str());
  ClearOldShaders(shaders);
  r.name = !launch.title.empty() ? launch.title : r.game.name;

  WatchTheEnd();
  sem_init(&s_driver_crashed, 0, 0);
  HandleSignals();
  std::thread(WaitForDriver).detach();
  // The last line on stderr is for whoever started the program
  SDL_SetLogOutputFunction([](void*, int, SDL_LogPriority, const char* text) { Log("sdl: %s", text); }, nullptr);
  input::Prepare();
  SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
  // It only draws borders, and the window has its own bar. If the desktop goes away it can loop for ever
  SDL_SetHint(SDL_HINT_VIDEO_WAYLAND_ALLOW_LIBDECOR, "0");
  SDL_SetAppMetadata(r.name.c_str(), nullptr, AppId());
  if (!SDL_Init(SDL_INIT_VIDEO)) return Fail("no-window", std::string("no window could be opened: ") + SDL_GetError());
  MakeOverlay(launch);
  if (!SDL_Vulkan_LoadLibrary(nullptr)) return Fail("no-graphics", "the graphics card or the sound could not be used");
  if (!MakeWindow(launch.windowed)) return Fail("no-window", std::string("no window could be opened: ") + SDL_GetError());

  char why[512] = "";
  if (!run_open_graphics(shaders.c_str(), why, sizeof why))
  {
    Log("error graphics: %s", why);
    Fail("no-graphics", "the graphics card or the sound could not be used");
    End(1);
  }
  const int scale = ResolutionScale(run_graphics_memory());
  Log("graphics: %s, %d MiB of its own, %d times the resolution", run_graphics_name(), run_graphics_memory(), scale);
  r.patch_folder = PatchFolder().string() + "/", r.shipped = ShippedFolder().string() + "/";
  for (const std::string& patch : r.patches.patches) Log("patch: %s", patch.c_str());
  const std::string data = r.data.string(), hard_disk = r.hard_disk.string();
  NicknameSetup nickname{};
  nickname.given = Get("player_name").c_str(), nickname.folder = data.c_str(), nickname.hard_disk = hard_disk.c_str();
  nickname.title = r.game.title_id, nickname.log = [](const char* line) { Log("%s", line); };
  nickname_start(&nickname);
  r.options = CoreOptions(scale, run_disc_can_be_fast(r.game.title_id));
  run_set_hard_disk(hard_disk.c_str());
  std::thread(RemoveOldCacheDrives, r.hard_disk).detach();
  UseContent(launch.content, r.game, r.hard_disk);
  run_show_fps(On("show_fps"));
  run_set_volume(StoredVolume());

  pogue_overlay_set_state_slots(r.overlay, STATE_SLOTS);
  for (int slot = 0; slot < STATE_SLOTS; ++slot) ShowSlot(slot);
  pogue_overlay_set_volume(r.overlay, StoredVolume());
  pogue_overlay_set_screenshot(r.overlay, true);
  // (after the menu, which opens every controller that is there when it starts)
  if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) Log("error the controllers can't be read: %s", SDL_GetError());
  script::Start(r.window);
  input::Open(On("rumble"));
  run_set_players(r.players = input::Players());
  if (!Parent()) SDL_ShowWindow(r.window);
  r.mouse_at = SDL_GetTicks();

  const std::string state = launch.state ? StateFile(launch.state - 1).string() : "";
  if (!state.empty() && run_state_unfit(state.c_str())) r.error_code = "bad-state", r.error = "the saved state could not be loaded";
  else if (StartRun(state.empty() ? nullptr : state.c_str(), false)) Loop();
  Quit();
}

} // namespace pogue
