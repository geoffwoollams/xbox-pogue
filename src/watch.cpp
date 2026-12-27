#include "watch.h"

#include "common.h"

#include <SDL3/SDL_events.h>

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <thread>

namespace pogue::watch {

namespace {

// In milliseconds
constexpr uint64_t FOR_WINDOW = 1000; // its thread gets this long to begin with the end
constexpr uint64_t FOR_WORK = 2000;   // this long may pass with no sign of work
constexpr uint64_t FOR_TURNS = 5000;  // and this long with no more than waiting for turns on a busy computer
constexpr uint64_t AT_MOST = 12000;   // Pogue ends a runner by force after 15 seconds
constexpr uint64_t STUCK = 1000;      // a picture that takes longer
constexpr uint64_t LOOK_EVERY = 50;
constexpr uint64_t THREADS_EVERY = 250;
constexpr const char* NAME = "ending";

Asks s_asks;
sem_t s_wanted;
std::atomic<bool> s_ending;

// Held by the window's thread, but for when it is Away
std::mutex s_desktop;
std::atomic<uint64_t> s_away_since; // 0: it isn't

static_assert(std::atomic<bool>::is_always_lock_free && std::atomic<uint64_t>::is_always_lock_free);

uint64_t Now()
{
  timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return uint64_t(now.tv_sec) * 1000 + uint64_t(now.tv_nsec) / 1'000'000;
}

void Sleep(uint64_t milliseconds)
{
  timespec time{time_t(milliseconds / 1000), long(milliseconds % 1000 * 1'000'000)};
  while (nanosleep(&time, &time) && errno == EINTR) {}
}

bool ReadText(const std::string& path, char* text, size_t size)
{
  const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (file < 0) return false;
  const ssize_t got = read(file, text, size - 1);
  close(file);
  text[got > 0 ? got : 0] = 0;
  return got > 0;
}

// Whether the threads that matter get on: they wait for a disk, or for their turn on a busy computer. One that computes
// without an end waits for its turns too, so that counts for a second of its time only
class Threads
{
public:
  // The window's thread waits; those that work on the end wait for their turn; any other waits for a disk
  bool window = false, end = false, disk = false;

  void Look()
  {
    constexpr unsigned long long ENOUGH = THREADS_EVERY * 1'000'000 / 8, COMPUTES = 1'000'000'000;
    std::map<int, Times> found;
    disk = window = end = false;
    DIR* const folder = opendir("/proc/self/task");
    while (const dirent* const entry = folder ? readdir(folder) : nullptr)
    {
      const int id = std::atoi(entry->d_name);
      char text[512];
      const std::string path = std::string("/proc/self/task/") + entry->d_name;
      if (id <= 0 || !ReadText(path + "/stat", text, sizeof text)) continue;
      const char* const name = std::strchr(text, '(');
      const char* const rest = name ? std::strrchr(text, ')') : nullptr;
      if (!rest || rest[1] != ' ') continue;
      if (rest[2] == 'D') (id == getpid() ? window : disk) = true;
      const std::string called(name + 1, rest);
      if (id != getpid() && called != "console" && called != NAME) continue;
      Times now;
      if (!ReadText(path + "/schedstat", text, sizeof text) || std::sscanf(text, "%llu %llu", &now.ran, &now.waited) != 2) continue;
      const auto before = times_.find(id);
      now.first = before == times_.end() ? now.ran : before->second.first;
      if (before != times_.end() && now.waited - before->second.waited >= ENOUGH && now.ran - now.first < COMPUTES)
        (id == getpid() ? window : end) = true;
      found[id] = now;
    }
    if (folder) closedir(folder);
    times_ = std::move(found);
  }

private:
  struct Times
  {
    unsigned long long ran = 0, waited = 0, first = 0;
  };
  std::map<int, Times> times_;
};

void WaitForEnd()
{
  while (sem_wait(&s_wanted)) {}
  uint64_t start = Now(), worked_at = start, step_at = start, window_at = start, threads_at = start, last = start, step = s_asks.step();
  bool taken_over = false;
  Threads threads;
  threads.Look();
  for (;;)
  {
    Sleep(LOOK_EVERY);
    const uint64_t now = Now();
    // The whole process stood still, or its turn didn't come
    if (const uint64_t late = now - last; late > 4 * LOOK_EVERY)
    {
      const uint64_t lost = late - LOOK_EVERY;
      start += lost, worked_at += lost, step_at += lost, window_at += lost, threads_at += lost;
    }
    last = now;
    if (const uint64_t step_now = s_asks.step(); step_now != step) step = step_now, worked_at = step_at = now;
    if (s_asks.writes()) worked_at = step_at = now;
    if (now - threads_at >= THREADS_EVERY)
    {
      threads_at = now;
      threads.Look();
      if (threads.disk) worked_at = step_at = now;
      if (now - step_at < FOR_TURNS && threads.window) window_at = now;
      if (now - step_at < FOR_TURNS && (threads.window || threads.end)) worked_at = now;
    }
    if (!taken_over && !s_asks.at_it() && now - window_at >= FOR_WINDOW)
    {
      taken_over = true, worked_at = now;
      Log("error the window's thread is stuck, and the game is ended without it");
      std::thread([] { NameThread(), s_asks.take_over(); }).detach();
    }
    else if (now - worked_at >= FOR_WORK || now - start >= AT_MOST) s_asks.force(long(now - start < AT_MOST ? AT_MOST - (now - start) : 0));
  }
}

// A thread of its own too, as reading events can get stuck where the window's thread is
void WatchDesktop()
{
  for (;;)
  {
    Sleep(2 * LOOK_EVERY);
    const uint64_t since = s_away_since;
    if (!since || Now() - since < STUCK || s_ending || !s_desktop.try_lock()) continue;
    // Still the same picture? The events stay where they are, for the window's thread if it comes back
    if (s_away_since == since)
    {
      SDL_PumpEvents();
      if (s_asks.wants_out(Now() - since)) End();
    }
    s_desktop.unlock();
  }
}

} // namespace

void Start(const Asks& asks)
{
  s_asks = asks;
  sem_init(&s_wanted, 0, 0);
  s_desktop.lock();
  // Signals are for the other threads
  sigset_t all, before;
  sigfillset(&all);
  for (const int crash : {SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL}) sigdelset(&all, crash);
  pthread_sigmask(SIG_SETMASK, &all, &before);
  std::thread(WaitForEnd).detach();
  std::thread(WatchDesktop).detach();
  pthread_sigmask(SIG_SETMASK, &before, nullptr);
}

void End()
{
  const int error = errno;
  if (!s_ending.exchange(true)) sem_post(&s_wanted);
  errno = error;
}

bool Ending() { return s_ending; }

void NameThread() { pthread_setname_np(pthread_self(), NAME); }

Away::Away()
{
  s_away_since = Now();
  s_desktop.unlock();
}

Away::~Away()
{
  s_desktop.lock();
  s_away_since = 0;
}

} // namespace pogue::watch
