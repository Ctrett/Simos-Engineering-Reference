// Fake Simos 18 ECU for the `demo` env (and the host tests): answers UDS 0x22 requests with sweeping
// values for every channel, encoded with the inverse of the car file's conversion, so the whole path
// (scheduler -> request -> reply -> decode -> DATA) runs at a desk. Plain C++.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "channels_gen.h"

namespace halo {

// The value the fake ECU reports for a channel at time t (seconds). NaN for channels it doesn't know.
float demoValue(uint16_t channel, float t);

// Builds the reply to one UDS request. Returns its length (0 = no reply). Unknown DIDs, or the DID
// in rejectDid (0 = none), get NRC 0x31 like a real ECU.
size_t demoRespond(const EcuRead* reads, int nReads, const uint8_t* req, size_t n, float t, uint8_t* out,
                   size_t cap, uint16_t rejectDid = 0);

}  // namespace halo
