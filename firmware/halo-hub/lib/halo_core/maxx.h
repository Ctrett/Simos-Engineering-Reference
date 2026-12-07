// M-Gauge compatibility: Halo channel values -> MaxxECU "default CAN v1.3" frames, wrapped in the
// 20-byte "WEGM" ESP-NOW packet an M-Gauge 1.1.0 ESP-NOW host sends (see firmware/mgauge-bridge).
// Same mapping as mgauge-bridge, ported to Halo channel ids. Plain C++, no Arduino dependency.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace halo {

struct MaxxFrame {
  uint32_t id;
  uint8_t dlc;
  uint8_t d[8];
};

constexpr int MAXX_MAX_FRAMES = 12;
constexpr size_t WEGM_PACKET = 20;

// get(channel, ctx) returns the current value or NaN. Returns the number of frames written to out
// (out must hold MAXX_MAX_FRAMES).
typedef float (*ValueGetter)(uint16_t channel, void* ctx);
int buildMaxxFrames(ValueGetter get, void* ctx, MaxxFrame* out);

// The polled channels the frames use (so the hub can keep them subscribed while compat is on).
int maxxChannels(uint16_t* out, int cap);

// 'W','E','G','M', 1, 1, dlc u16, id u32, data[8]
void encodeWegm(const MaxxFrame& f, uint8_t out[WEGM_PACKET]);

}  // namespace halo
