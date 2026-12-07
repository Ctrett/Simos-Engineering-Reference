#include "demo_ecu.h"

#include <math.h>

namespace halo {

float demoValue(uint16_t ch, float t) {
  float s = (sinf(t * 0.6f) + 1) / 2;          // 0..1, ~10 s cycle
  switch (ch) {
    case CH_RPM: return 900 + s * 5800;
    case CH_MAP: return 35 + s * 210;
    case CH_MAP_TARGET: return 40 + s * 215;
    case CH_BARO: return 98.0f + 0.5f * sinf(t * 0.05f);
    case CH_LAMBDA: return 1.0f - s * 0.2f;
    case CH_LAMBDA_TARGET: return 1.0f - s * 0.22f;
    case CH_IGN: return 25 - s * 22;
    case CH_SPEED: return s * 180;
    case CH_PEDAL: return s * 100;
    case CH_COOLANT: return 90 + s * 6;
    case CH_OIL_TEMP: return 95 + s * 30;      // crosses a 120 C alert at the top of the sweep
    case CH_IAT: return 25 + s * 20;
    case CH_KNOCK1: return 0;
    case CH_KNOCK2: return s > 0.9f ? -1.5f : 0;
    case CH_KNOCK3: return 0;
    case CH_KNOCK4: return s > 0.95f ? -0.75f : 0;
    case CH_GEAR: return (float)(1 + (int)(s * 5.99f));
    case CH_BATT: return 14.1f - s * 0.3f;
    case CH_TURBO_SPEED: return 40 + s * 140;
    case CH_WASTEGATE: return s * 90;
    case CH_TORQUE: return s * 420;
    default: return NAN;
  }
}

size_t demoRespond(const EcuRead* reads, int nReads, const uint8_t* req, size_t n, float t, uint8_t* out,
                   size_t cap, uint16_t rejectDid) {
  if (n < 3 || req[0] != 0x22 || (n - 1) % 2) {
    if (cap < 3 || n < 1) return 0;
    out[0] = 0x7F;
    out[1] = req[0];
    out[2] = 0x13;                             // incorrect message length
    return 3;
  }
  size_t o = 0;
  out[o++] = 0x62;
  for (size_t i = 1; i + 1 < n; i += 2) {
    uint16_t did = (uint16_t)((req[i] << 8) | req[i + 1]);
    const EcuRead* r = nullptr;
    for (int k = 0; k < nReads; k++)
      if (reads[k].did == did) r = &reads[k];
    if (!r || did == rejectDid) {
      out[0] = 0x7F;
      out[1] = 0x22;
      out[2] = 0x31;                           // request out of range
      return 3;
    }
    if (o + 2 + r->len > cap) return 0;
    // conversions are linear: value = a * raw + b
    float b = r->convert(0), a = r->convert(1) - b;
    float v = demoValue(r->channel, t);
    long raw = a != 0 ? lroundf((v - b) / a) : 0;
    long lo = r->isSigned ? -(1L << (r->len * 8 - 1)) : 0;
    long hi = r->isSigned ? (1L << (r->len * 8 - 1)) - 1 : (1L << (r->len * 8)) - 1;
    if (raw < lo) raw = lo;
    if (raw > hi) raw = hi;
    out[o++] = (uint8_t)(did >> 8);
    out[o++] = (uint8_t)did;
    for (int k = r->len - 1; k >= 0; k--) out[o++] = (uint8_t)((unsigned long)raw >> (8 * k));
  }
  return o;
}

}  // namespace halo
