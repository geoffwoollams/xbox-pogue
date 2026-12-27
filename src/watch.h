// Ends the program when the player wants out and the window's thread doesn't get there: something is stuck in the game, in a
// driver or on a disk. What takes long because it is being written, or because the computer is busy, isn't cut off.
#pragma once

#include <cstdint>

namespace pogue::watch {

struct Asks
{
  // Something is being written that would be lost
  bool (*writes)();
  // Changes with each step of the end that is done
  uint64_t (*step)();
  // The window's thread isn't at the end yet, and doesn't get there: ends the run in its place, and the program with it if
  // that works. On a thread of its own
  void (*take_over)();
  // Whether the window's thread is at it
  bool (*at_it)();
  // The writes the game has asked for are waited for, this many milliseconds at most; then the process ends
  void (*force)(long most);
  // Whether the player wants out, by the window's events, which nobody has dealt with for so many milliseconds
  bool (*wants_out)(uint64_t stuck);
};

// The window's thread calls it, before there is a window
void Start(const Asks& asks);

// The program is to end now. Also for signal handlers
void End();
bool Ending();

// Threads that work on the end are called by this, so that they can be told from the game's
void NameThread();

// While one of these lives, the window's thread uses neither SDL's window and events nor the overlay. When that takes longer
// than a second, the events are looked at in its place
struct Away
{
  Away();
  ~Away();
  Away(const Away&) = delete;
  Away& operator=(const Away&) = delete;
};

} // namespace pogue::watch
