#include "gps.h"
#include <Wire.h>
#include "config.h"

namespace gps {
namespace {
constexpr uint8_t A_CFG = 0x50, A_READ = 0x54, A_WRITE = 0x58;
constexpr int UART_RX = 18, UART_TX = 17;

Fix gFix, gPend;           // gPend collects GGA until the matching RMC arrives
uint32_t gLastNmea = 0, gRateT0 = 0, gRateN = 0;
float gHz = 0;
const char* gVia = "-";

struct LineBuf {
  char b[120];
  uint8_t n = 0;
};
LineBuf lbI2c, lbUart;

enum class St { Idle, WaitLen, WaitData };
St st = St::Idle;
uint32_t stAt = 0, want = 0;
uint8_t buf[1024];

bool i2cWrite(uint8_t addr, const uint8_t* d, size_t n) {
  Wire.beginTransmission(addr);
  Wire.write(d, n);
  return Wire.endTransmission() == 0;
}
size_t i2cRead(uint8_t addr, uint8_t* d, size_t n) {
  size_t got = Wire.requestFrom(addr, n);
  for (size_t i = 0; i < got; i++) d[i] = Wire.read();
  return got;
}
void le32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// ---- NMEA ----
double parseCoord(const char* s, const char* hemi) {
  if (!*s) return NAN;
  double v = atof(s);
  int deg = (int)(v / 100);
  double c = deg + (v - deg * 100) / 60.0;
  if (*hemi == 'S' || *hemi == 'W') c = -c;
  return c;
}
double parseTod(const char* s) {
  if (strlen(s) < 6) return NAN;
  int hh = (s[0] - '0') * 10 + (s[1] - '0');
  int mm = (s[2] - '0') * 10 + (s[3] - '0');
  return hh * 3600 + mm * 60 + atof(s + 4);
}

void sentence(char* line, bool fromUart) {
  // verify checksum
  char* star = strchr(line, '*');
  if (line[0] != '$' || !star) return;
  uint8_t cs = 0;
  for (char* p = line + 1; p < star; p++) cs ^= (uint8_t)*p;
  if (strtol(star + 1, nullptr, 16) != cs) return;
  *star = 0;
  char* f[20];
  int nf = 0;
  for (char* p = line; nf < 20;) {
    f[nf++] = p;
    char* c = strchr(p, ',');
    if (!c) break;
    *c = 0;
    p = c + 1;
  }
  if (strlen(f[0]) < 6) return;
  const char* type = f[0] + 3;
  gLastNmea = millis();
  gVia = fromUart ? "UART" : "I2C";
  if (!strcmp(type, "GGA") && nf >= 10) {
    gPend.sats = atoi(f[7]);
    gPend.hdop = *f[8] ? atof(f[8]) : 99;
    gPend.alt = atof(f[9]);
  } else if (!strcmp(type, "RMC") && nf >= 10) {
    Fix x = gPend;
    x.valid = f[2][0] == 'A';
    x.tod = parseTod(f[1]);
    double la = parseCoord(f[3], f[4]), lo = parseCoord(f[5], f[6]);
    if (!isnan(la)) x.lat = la;
    if (!isnan(lo)) x.lon = lo;
    x.speedKmh = atof(f[7]) * 1.852f;
    x.course = atof(f[8]);
    x.ms = millis();
    x.seq = gFix.seq + 1;
    if (isnan(x.tod)) x.valid = false;
    gFix = x;
    gRateN++;
  }
}

void feed(LineBuf& lb, const uint8_t* d, size_t n, bool fromUart) {
  for (size_t i = 0; i < n; i++) {
    char c = (char)d[i];
    if (c == '$') lb.n = 0;
    if (c == '\r' || c == '\n') {
      if (lb.n > 6) {
        lb.b[lb.n] = 0;
        sentence(lb.b, fromUart);
      }
      lb.n = 0;
    } else if (lb.n < sizeof(lb.b) - 1 && c >= 32 && c < 127) {
      lb.b[lb.n++] = c;
    }
  }
}

void sendCommand(const char* body) {
  char s[64];
  uint8_t cs = 0;
  for (const char* p = body; *p; p++) cs ^= (uint8_t)*p;
  int n = snprintf(s, sizeof s, "$%s*%02X\r\n", body, cs);
  Serial1.write((const uint8_t*)s, n);
  // I2C: announce the length on 0x50, then write the bytes to 0x58
  uint8_t h[8] = {0x00, 0x10, 0x51, 0xAA};
  le32(h + 4, n);
  if (i2cWrite(A_CFG, h, 8)) {
    delay(GPS_I2C_STEP_MS);
    i2cWrite(A_WRITE, (const uint8_t*)s, n);
  }
  delay(GPS_I2C_STEP_MS * 2);
}
}  // namespace

void begin() {
  Serial1.setRxBufferSize(2048);
  Serial1.begin(115200, SERIAL_8N1, UART_RX, UART_TX);
  char cmd[32];
  snprintf(cmd, sizeof cmd, "PAIR050,%d", GPS_FIX_INTERVAL_MS);   // fix interval
  sendCommand(cmd);
  // only RMC (speed/position/time) and GGA (sats/HDOP); drop GLL, GSA, GSV, VTG
  sendCommand("PAIR062,0,1");
  sendCommand("PAIR062,4,1");
  sendCommand("PAIR062,1,0");
  sendCommand("PAIR062,2,0");
  sendCommand("PAIR062,3,0");
  sendCommand("PAIR062,5,0");
  gRateT0 = millis();
}

void loop() {
  uint32_t now = millis();
  // UART (if the -G board routes the LC76G to GPIO17/18)
  int avail = Serial1.available();
  if (avail > 0) {
    uint8_t tmp[256];
    size_t n = Serial1.readBytes(tmp, min(avail, (int)sizeof tmp));
    feed(lbUart, tmp, n, true);
  }
  // I2C: ask how much is buffered, then read it
  switch (st) {
    case St::Idle:
      if (now - stAt >= 20) {
        const uint8_t q[8] = {0x08, 0x00, 0x51, 0xAA, 0x04, 0x00, 0x00, 0x00};
        if (i2cWrite(A_CFG, q, 8)) st = St::WaitLen;
        stAt = now;
      }
      break;
    case St::WaitLen:
      if (now - stAt >= GPS_I2C_STEP_MS) {
        uint8_t l[4];
        uint32_t len = 0;
        if (i2cRead(A_READ, l, 4) == 4) len = l[0] | (l[1] << 8) | (l[2] << 16) | ((uint32_t)l[3] << 24);
        st = St::Idle;
        stAt = now;
        if (len == 0 || len > 0x100000) break;
        want = min(len, (uint32_t)sizeof buf);
        uint8_t h[8] = {0x00, 0x20, 0x51, 0xAA};
        le32(h + 4, want);
        if (i2cWrite(A_CFG, h, 8)) st = St::WaitData;
      }
      break;
    case St::WaitData:
      if (now - stAt >= GPS_I2C_STEP_MS) {
        size_t got = i2cRead(A_READ, buf, want);
        feed(lbI2c, buf, got, false);
        st = St::Idle;
        stAt = now;
      }
      break;
  }
  if (now - gRateT0 >= 2000) {
    gHz = gRateN * 1000.0f / (now - gRateT0);
    gRateN = 0;
    gRateT0 = now;
  }
}

const Fix& fix() { return gFix; }
bool present() { return gLastNmea && millis() - gLastNmea < 3000; }
float rateHz() { return gHz; }
const char* via() { return present() ? gVia : "-"; }

}  // namespace gps
