// env:demo: a fake Simos 18 on the other end of the "bus". Requests from the scheduler are answered
// after DEMO_ECU_LATENCY_MS by halo::demoRespond (lib/halo_core/demo_ecu.cpp), so the scheduler,
// decoding, DATA broadcast, alerts and M-Gauge frames all run exactly as with a car.
#include "config.h"
#include "ecu.h"
#if HUB_SOURCE_DEMO
#include "channels_gen.h"
#include "demo_ecu.h"

namespace ecu {
namespace {
uint8_t gReq[64];
size_t gReqLen = 0;
bool gPending = false;
uint32_t gDueAt = 0;
Response gReply;
bool gHaveReply = false;
}  // namespace

bool begin() { return true; }
void end() {}

void loop() {
  if (gPending && (int32_t)(millis() - gDueAt) >= 0) {
    gPending = false;
    size_t n = halo::demoRespond(halo::SIMOS18_READS, halo::SIMOS18_READ_COUNT, gReq, gReqLen, millis() / 1000.0f,
                                 gReply.data, sizeof(gReply.data), DEMO_REJECT_DID);
    gReply.len = (uint16_t)n;
    gHaveReply = n > 0;
  }
}

bool ready() { return true; }

bool send(const uint8_t* uds, size_t len) {
  if (gPending || len > sizeof(gReq)) return false;
  memcpy(gReq, uds, len);
  gReqLen = len;
  gPending = true;
  gDueAt = millis() + DEMO_ECU_LATENCY_MS;
  return true;
}

bool receive(Response& out) {
  if (!gHaveReply) return false;
  out = gReply;
  gHaveReply = false;
  return true;
}

const char* name() { return "demo (fake ECU)"; }

}  // namespace ecu
#endif  // HUB_SOURCE_DEMO
