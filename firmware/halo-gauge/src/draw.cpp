#include "draw.h"

namespace col {
uint16_t parse(const char* s, uint16_t fb) {
  if (!s || !*s) return fb;
  if (s[0] == '#' && strlen(s) == 7) {
    uint32_t v = strtoul(s + 1, nullptr, 16);
    return RGB565((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
  }
  struct { const char* n; uint16_t c; } names[] = {{"text", TEXT}, {"sub", SUB}, {"dim", DIM}, {"accent", ACCENT},
                                                     {"ok", OK}, {"warn", WARN}, {"crit", CRIT}};
  for (auto& e : names)
    if (!strcmp(s, e.n)) return e.c;
  return fb;
}
}  // namespace col

const uint8_t* fontFor(const char* f, bool digitsOnly) {
  if (!f) f = "m";
  if (!strcmp(f, "s")) return u8g2_font_helvB14_tr;
  if (!strcmp(f, "l")) return digitsOnly ? u8g2_font_logisoso42_tn : u8g2_font_logisoso42_tr;
  if (!strcmp(f, "xl")) return digitsOnly ? u8g2_font_logisoso78_tn : u8g2_font_logisoso42_tr;
  if (!strcmp(f, "xxl")) return digitsOnly ? u8g2_font_logisoso92_tn : u8g2_font_logisoso42_tr;
  return u8g2_font_helvB18_tf;
}

void textAt(const char* s, int x, int y, const uint8_t* font, uint16_t color, int align) {
  gfx->setFont(font);
  gfx->setTextColor(color);
  int16_t x1, y1;
  uint16_t w, h;
  gfx->getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  int px = align == 0 ? x - (int)w / 2 - x1 : (align < 0 ? x - x1 : x - (int)w - x1);
  gfx->setCursor(px, y);
  gfx->print(s);
}

void fmt(char* b, size_t n, float x, int decimals) {
  if (isnan(x)) snprintf(b, n, "--");
  else snprintf(b, n, "%.*f", decimals, x);
}

void fmtLap(char* b, size_t n, float t, int decimals) {
  if (isnan(t)) {
    snprintf(b, n, "-:--");
    return;
  }
  int m = (int)(t / 60);
  snprintf(b, n, "%d:%0*.*f", m, decimals ? 3 + decimals : 2, decimals, t - m * 60);
}

void arc(int r1, int r2, float a0, float a1, uint16_t c) {
  if (a1 <= a0) return;
  while (a0 >= 360) a0 -= 360, a1 -= 360;
  while (a0 < 0) a0 += 360, a1 += 360;
  if (a1 > 360) {
    gfx->fillArc(CX, CY, r1, r2, a0, 360, c);
    gfx->fillArc(CX, CY, r1, r2, 0, a1 - 360, c);
  } else {
    gfx->fillArc(CX, CY, r1, r2, a0, a1, c);
  }
}

void hbar(int x, int y, int w, int h, float t, uint16_t c) {
  gfx->fillRoundRect(x, y, w, h, h / 2, col::DIM);
  if (!isnan(t)) gfx->fillRoundRect(x, y, max(h, (int)(w * constrain(t, 0.0f, 1.0f))), h, h / 2, c);
}
