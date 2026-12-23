// What RPCS3's core asks of whoever runs it
#pragma once

#include "common.h"

#include "util/atomic.hpp"

#include <functional>
#include <memory>

class GSFrameBase;

// Runs something on the main thread, now or later; then sets and wakes `wake`
void on_main(std::function<void()> work, atomic_t<u32>* wake = nullptr);
// Runs what is waiting. The main thread only
void run_waiting();
// What the main thread does while RPCS3 makes it wait: the window's events
extern std::function<void()> g_while_waiting;
extern void (*g_game_ended)(); // RPCS3 calls it (our patch) when a game has ended for good
// Called when there is new work for the main thread, from any thread
extern std::function<void()> g_wake_main;

// The callbacks that don't depend on a window
void common_callbacks();
