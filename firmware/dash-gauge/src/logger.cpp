#include "logger.h"
#include <FS.h>
#include <SD_MMC.h>
#include "config.h"
#include "gps.h"
#include "pids.h"

namespace logger {
namespace {
bool gCard = false, gRec = false;
File gFile;
char gName[24] = "-";
uint32_t gRows = 0, lastRowAt = 0, lastFlushAt = 0, lastActiveAt = 0, t0 = 0;

void openNew() {
  for (int i = 1; i < 10000; i++) {
    snprintf(gName, sizeof gName, "/log_%04d.csv", i);
    if (!SD_MMC.exists(gName)) break;
  }
  gFile = SD_MMC.open(gName, FILE_WRITE);
  if (!gFile) {
    gCard = false;
    return;
  }
  gFile.print("time_s,utc,lat,lon,gps_kmh,course,sats,hdop");
  for (int i = 0; i < P_COUNT; i++) {
    gFile.print(',');
    gFile.print(PIDS[i].name);
  }
  gFile.println(",g_lat,g_long");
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

void loop(bool active, float gLat, float gLong) {
  if (!gCard) return;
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
  if (now - lastRowAt < 1000 / LOG_HZ) return;
  lastRowAt = now;
  const gps::Fix& f = gps::fix();
  char line[512];
  int n = snprintf(line, sizeof line, "%.2f,%.2f,%.7f,%.7f,%.1f,%.0f,%u,%.1f", (now - t0) / 1000.0f,
                   f.valid ? f.tod : 0.0, f.valid ? f.lat : 0.0, f.valid ? f.lon : 0.0, f.valid ? f.speedKmh : 0.0f,
                   f.course, f.sats, f.hdop);
  for (int i = 0; i < P_COUNT && n < (int)sizeof line - 16; i++) {
    float v = PIDS[i].value;
    n += isnan(v) ? snprintf(line + n, sizeof line - n, ",") : snprintf(line + n, sizeof line - n, ",%.2f", v);
  }
  snprintf(line + n, sizeof line - n, ",%.3f,%.3f", gLat, gLong);
  if (gFile.println(line) == 0) {     // card pulled / full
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
  File p = SD_MMC.open("/perf.csv", FILE_APPEND);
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
