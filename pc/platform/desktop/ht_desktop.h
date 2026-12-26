#pragma once
// The PC program: its window (output_window.cpp) and its start
// (main_desktop.cpp). The window is made on the main thread before HomeTiles
// starts; HomeTiles' output finds it from its loop task.

// Opens the window for a picture of width x height. Main thread.
bool ht_window_open(int width, int height, const char* title);
// Runs the window's events and pictures until it is closed. Main thread.
void ht_window_run();
