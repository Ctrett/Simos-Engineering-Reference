#include "logger.h"
#include <FS.h>
#include <SD_MMC.h>
#include "channels_gen.h"
#include "config.h"
#include "gps.h"
#include "net.h"
#include "settings.h"
#include "values.h"

using namespace halo;

namespace logger {
namespace {
bool gCard = false, gRec = false, gMark = false;
File gFile;
char gName[32] = "-";
uint32_t gRows = 0, lastRowAt = 0, lastFlushAt = 0, lastActiveAt = 0, t0 = 0;

const char* unitText(Unit u) {
  static const char* const T[] = {"kPa", "C", "rpm", "km/h", "%", "deg", "lambda", "V", "Nm", "krpm", "", "g", "m", "s", "deg", ""};
  return T[u];
}
bool logged(const ChannelInfo& c) { return c.id < 0x3000 || c.id >= 0x3010; }   // GPS columns are written separately

void openNew() {
  SD_MMC.mkdir("/logs");
  for (int i = 1; i < 10000; i++) {
    snprintf(gName, sizeof gName, "/logs/log_%04d.csv", i);
    if (!SD_MMC.exists(gName)) break;
  }
  gFile = SD_MMC.open(gName, FILE_WRITE);
  if (!gFile) {
    gCard = false;
    return;
  }
  gFile.printf("# halo-log v1 car=simos18 device=%06lX fw=%s\n", (unsigned long)net::myId(), FW_VERSION_STR);
  gFile.print("time_s,utc,lat,lon,gps_kmh,course,sats,hdop");
  for (const ChannelInfo& c : CHANNELS) {
    if (!logged(c)) continue;
    const char* u = unitText(c.unit);
    if (*u) gFile.printf(",%s[%s]", c.key, u);
    else gFile.printf(",%s", c.key);
  }
  gFile.println(",mark");
  gRec = true;
  gRows = 0;
  t0 = millis();
  Serial.printf("logging to %s\n", gName);
}

void closeFile() {
  if (gFile) gFile.close();
  gRec = false;
}
}  // namespace

void begin() {
  SD_MMC.setPins(2, 1, 3);
  gCard = SD_MMC.begin("/sdcard", true);
  Serial.println(gCard ? "microSD ready" : "no microSD card");
}

void mark() { gMark = true; }

void loop(bool active) {
  if (!gCard || !settings::get().logAuto) return;
  uint32_t now = millis();
  if (active) lastActiveAt = now;
  if (!gRec) {
    if (active) openNew();
    if (!gRec) return;
  }
  if (now - lastActiveAt > LOG_STOP_AFTER_S * 1000UL) {
    closeFile();
    return;
  }
  if (now - lastRowAt < 1000u / settings::get().logHz) return;
  lastRowAt = now;
  const gps::Fix& f = gps::fix();
  char line[768];
  int n = snprintf(line, sizeof line, "%.2f,%.2f,%.7f,%.7f,%.1f,%.0f,%u,%.1f", (now - t0) / 1000.0f,
                   f.valid ? f.tod : 0.0, f.valid ? f.lat : 0.0, f.valid ? f.lon : 0.0, f.valid ? f.speedKmh : 0.0f,
                   f.course, f.sats, f.hdop);
  for (const ChannelInfo& c : CHANNELS) {
    if (!logged(c) || n > (int)sizeof line - 20) continue;
    float v = values::get(c.id);
    n += isnan(v) ? snprintf(line + n, sizeof line - n, ",") : snprintf(line + n, sizeof line - n, ",%.3f", v);
  }
  snprintf(line + n, sizeof line - n, ",%d", gMark ? 1 : 0);
  gMark = false;
  if (gFile.println(line) == 0) {
    closeFile();
    gCard = false;
    return;
  }
  gRows++;
  if (now - lastFlushAt > 2000) {
    gFile.flush();
    lastFlushAt = now;
  }
}

void perfResult(const char* name, float t, float trapKmh) {
  if (!gCard) return;
  SD_MMC.mkdir("/logs");
  File p = SD_MMC.open("/logs/perf.csv", FILE_APPEND);
  if (!p) return;
  if (p.size() == 0) p.println("run,seconds,trap_kmh,utc,log_file");
  const gps::Fix& f = gps::fix();
  p.printf("%s,%.2f,%.1f,%.1f,%s\n", name, t, trapKmh, f.tod, gName);
  p.close();
}

bool cardOk() { return gCard; }
bool recording() { return gRec; }
const char* file() { return gName; }
uint32_t rows() { return gRows; }
}  // namespace logger
