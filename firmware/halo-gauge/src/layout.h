// Layout-driven screens (spec/layout.md): load a JSON screen, draw it, report the channels it needs.
#pragma once
#include <Arduino.h>

namespace layout {
bool load(const char* path);        // false: shows an error screen instead
void draw();
const char* name();
const char* app();                  // non-null when the screen is a built-in app ("gmeter", "perf", "lap", "status")
int channels(uint16_t* out, int max);   // polled channels the screen needs (derived channels expanded)
void resetPeaks();
extern uint8_t shiftLevel;          // 0..4, from the hub's SHIFT event or computed locally
}  // namespace layout

// implemented in apps.cpp
void drawApp(const char* app);
