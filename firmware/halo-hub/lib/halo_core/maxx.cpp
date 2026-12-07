#include "maxx.h"

#include <math.h>
#include <string.h>

#include "channels_gen.h"

namespace halo {

namespace {
// writes v * scale as 16-bit little-endian at byte offset `at`, clamped; NaN -> 0
void put(MaxxFrame& f, uint8_t at, float v, float scale, bool isSigned) {
  long x = isnan(v) ? 0 : lroundf(v * scale);
  long lo = isSigned ? -32768 : 0, hi = isSigned ? 32767 : 65535;
  if (x < lo) x = lo;
  if (x > hi) x = hi;
  f.d[at] = (uint8_t)(x & 0xFF);
  f.d[at + 1] = (uint8_t)((x >> 8) & 0xFF);
}

const uint16_t kChannels[] = {CH_RPM,    CH_PEDAL,   CH_MAP,     CH_LAMBDA,  CH_IGN,    CH_SPEED,
                              CH_LAMBDA_TARGET, CH_KNOCK1, CH_KNOCK2, CH_KNOCK3, CH_KNOCK4, CH_BATT,
                              CH_BARO,   CH_IAT,     CH_COOLANT, CH_GEAR,    CH_WASTEGATE, CH_OIL_TEMP,
                              CH_MAP_TARGET, CH_TURBO_SPEED, CH_TORQUE};
}  // namespace

int maxxChannels(uint16_t* out, int cap) {
  int n = 0;
  for (uint16_t c : kChannels)
    if (n < cap) out[n++] = c;
  return n;
}

int buildMaxxFrames(ValueGetter get, void* ctx, MaxxFrame* out) {
  int n = 0;
  auto frame = [&](uint32_t id) -> MaxxFrame& {
    MaxxFrame& f = out[n++];
    f.id = id;
    f.dlc = 8;
    memset(f.d, 0, 8);
    return f;
  };
  auto v = [&](uint16_t ch) { return get(ch, ctx); };
  float lam = v(CH_LAMBDA);

  MaxxFrame& f520 = frame(0x520);
  put(f520, 0, v(CH_RPM), 1, false);           // RPM
  put(f520, 2, v(CH_PEDAL), 10, false);        // throttle % (accelerator pedal)
  put(f520, 4, v(CH_MAP), 10, false);          // MAP kPa (absolute)
  put(f520, 6, lam, 1000, false);              // lambda avg

  MaxxFrame& f521 = frame(0x521);
  put(f521, 0, lam, 1000, false);              // lambda A
  put(f521, 4, v(CH_IGN), 10, true);           // ignition timing

  MaxxFrame& f522 = frame(0x522);
  put(f522, 6, v(CH_SPEED), 10, false);        // vehicle speed km/h

  MaxxFrame& f527 = frame(0x527);
  put(f527, 6, v(CH_LAMBDA_TARGET), 1000, false);   // lambda target

  // knock: largest pull of the four cylinders (Simos reports pull as negative degrees)
  const uint16_t knock[4] = {CH_KNOCK1, CH_KNOCK2, CH_KNOCK3, CH_KNOCK4};
  float worst = 0;
  int worstCyl = 0;
  for (int c = 0; c < 4; c++) {
    float k = v(knock[c]);
    if (!isnan(k) && fabsf(k) > worst) {
      worst = fabsf(k);
      worstCyl = c + 1;
    }
  }
  MaxxFrame& f528 = frame(0x528);
  put(f528, 2, worst, 10, false);              // knock correction deg
  put(f528, 6, (float)worstCyl, 1, false);     // knock cylinder

  MaxxFrame& f530 = frame(0x530);
  put(f530, 0, v(CH_BATT), 100, false);        // battery V
  put(f530, 2, v(CH_BARO), 10, false);         // baro kPa
  put(f530, 4, v(CH_IAT), 10, true);           // IAT
  put(f530, 6, v(CH_COOLANT), 10, false);      // coolant

  MaxxFrame& f536 = frame(0x536);
  put(f536, 0, v(CH_GEAR), 1, true);           // gear
  put(f536, 2, v(CH_WASTEGATE), 10, false);    // "boost solenoid" = wastegate position %
  put(f536, 6, v(CH_OIL_TEMP), 10, true);      // oil temp

  MaxxFrame& f537 = frame(0x537);
  put(f537, 6, v(CH_MAP_TARGET), 10, false);   // boost target kPa (absolute)

  MaxxFrame& f538 = frame(0x538);
  put(f538, 0, v(CH_TURBO_SPEED), 10, false);  // User Chan 1 = turbo speed krpm
  put(f538, 2, v(CH_TORQUE), 10, true);        // User Chan 2 = torque Nm

  // Not part of the MaxxECU layout (M-Gauge ignores it): knock pull per cylinder, deg x100,
  // for the dash-gauge firmware's timing screen.
  MaxxFrame& f5f0 = frame(0x5F0);
  for (int c = 0; c < 4; c++) put(f5f0, (uint8_t)(c * 2), v(knock[c]), 100, true);
  return n;
}

void encodeWegm(const MaxxFrame& f, uint8_t p[WEGM_PACKET]) {
  p[0] = 'W';
  p[1] = 'E';
  p[2] = 'G';
  p[3] = 'M';
  p[4] = 0x01;
  p[5] = 0x01;
  p[6] = f.dlc;
  p[7] = 0;
  p[8] = (uint8_t)(f.id & 0xFF);
  p[9] = (uint8_t)((f.id >> 8) & 0xFF);
  p[10] = (uint8_t)((f.id >> 16) & 0xFF);
  p[11] = (uint8_t)((f.id >> 24) & 0xFF);
  memcpy(p + 12, f.d, 8);
}

}  // namespace halo
