// Display, colours and drawing helpers shared by the layout renderer and the built-in apps.
#pragma once
#include <Arduino_GFX_Library.h>
#include <U8g2lib.h>

extern Arduino_CO5300* panel;
extern Arduino_Canvas* gfx;

constexpr int LCD_W = 466, LCD_H = 466, CX = LCD_W / 2, CY = LCD_H / 2;

namespace col {
constexpr uint16_t BG = RGB565_BLACK;
constexpr uint16_t DIM = RGB565(38, 38, 46);
constexpr uint16_t TICK = RGB565(90, 90, 104);
constexpr uint16_t TEXT = RGB565_WHITE;
constexpr uint16_t SUB = RGB565(150, 150, 162);
constexpr uint16_t ACCENT = RGB565(0, 170, 255);
constexpr uint16_t OK = RGB565(0, 210, 120);
constexpr uint16_t WARN = RGB565(255, 170, 0);
constexpr uint16_t CRIT = RGB565(255, 40, 40);
uint16_t parse(const char* s, uint16_t fallback);   // "#RRGGBB" or theme name
}  // namespace col

const uint8_t* fontFor(const char* f, bool digitsOnly);   // s m l xl xxl
void textAt(const char* s, int x, int y, const uint8_t* font, uint16_t color, int align = 0);   // align -1 l, 0 c, 1 r
inline void textC(const char* s, int y, const uint8_t* font, uint16_t color) { textAt(s, CX, y, font, color, 0); }
void fmt(char* b, size_t n, float x, int decimals);
void fmtLap(char* b, size_t n, float t, int decimals);
void arc(int r1, int r2, float a0, float a1, uint16_t c);   // degrees, 0 = 3 o'clock, clockwise
void hbar(int x, int y, int w, int h, float t, uint16_t c);
