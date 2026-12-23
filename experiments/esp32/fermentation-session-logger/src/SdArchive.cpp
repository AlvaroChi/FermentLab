#include "SdArchive.h"

#include <SD.h>
#include <SPI.h>
#include <time.h>

#include <cmath>
#include <cstring>

#include "Config.h"
#include "CsvLog.h"

namespace {

// 2026-12-23_121005_vaso1.csv
void csvPath(const DoughTest& test, char* out, size_t size) {
  const time_t start = test.startEpoch;
  struct tm local = {};
  localtime_r(&start, &local);
  char stamp[24] = {};
  strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H%M%S", &local);
  snprintf(out, size, "%s/%s_vaso%u.csv", Config::CSV_DIRECTORY, stamp,
           static_cast<unsigned>(test.glass + 1));
}

const char* baseName(const char* path) {
  const char* slash = strrchr(path, '/');
  return slash == nullptr ? path : slash + 1;
}

}  // namespace

void SdArchive::begin(bool allowed) {
  allowed_ = allowed && Config::SD_CS_PIN >= 0;
  if (allowed_) mount();
}

fs::FS& SdArchive::filesystem() { return SD; }

void SdArchive::mount() {
  lastTryMs_ = millis();
  SPI.begin(Config::SD_SCK_PIN, Config::SD_MISO_PIN, Config::SD_MOSI_PIN,
            Config::SD_CS_PIN);
  ready_ = SD.begin(Config::SD_CS_PIN, SPI, Config::SD_FREQUENCY_HZ) &&
           SD.cardType() != CARD_NONE &&
           (SD.exists(Config::CSV_DIRECTORY) || SD.mkdir(Config::CSV_DIRECTORY));
  justMounted_ = ready_;
  if (!ready_) SD.end();
}

bool SdArchive::justMounted() {
  const bool value = justMounted_;
  justMounted_ = false;
  return value;
}

void SdArchive::failed() {
  if (!ready_) return;
  ready_ = false;
  justMounted_ = false;
  SD.end();
  lastTryMs_ = millis();
}

void SdArchive::service() {
  if (allowed_ && !ready_ && millis() - lastTryMs_ >= Config::SD_RETRY_MS) mount();
}

bool SdArchive::append(const DoughTest& test, const GlassReading& reading,
                       const char* deviceId, time_t now) {
  if (!ready_) return false;
  if (writeRow(test, reading, deviceId, now)) return true;
  // Card tolta e rimessa, o un contatto ballerino: un secondo tentativo subito.
  mount();
  return ready_ && writeRow(test, reading, deviceId, now);
}

bool SdArchive::writeRow(const DoughTest& test, const GlassReading& reading,
                         const char* deviceId, time_t now) {
  char path[56];
  csvPath(test, path, sizeof(path));
  File file = SD.open(path, FILE_APPEND);
  if (!file) {
    failed();
    return false;
  }
  char line[900];
  bool ok = true;
  if (file.size() == 0) {
    CsvHeader header = {};
    header.deviceId = deviceId;
    header.sessionId = test.sessionId;
    header.name = test.recipe.name;
    header.flour = test.recipe.flour;
    header.yeastType = test.recipe.yeastType;
    header.notes = test.recipe.notes;
    header.hydrationPct = test.recipe.hydrationPct;
    header.yeastPct = test.recipe.yeastPct;
    header.autolyseMin = test.recipe.autolyseMin;
    header.glass = test.glass + 1;
    header.startEpoch = test.startEpoch;
    const size_t n = csvHeader(line, sizeof(line), header);
    ok = n > 0 && file.write(reinterpret_cast<uint8_t*>(line), n) == n;
  }
  char local[24] = {};
  struct tm when = {};
  localtime_r(&now, &when);
  strftime(local, sizeof(local), "%d.%m.%Y %H:%M:%S", &when);
  CsvRow row = {};
  row.localTime = local;
  row.epoch = static_cast<uint32_t>(now);
  row.sequence = test.sequence - 1;
  row.minutes = test.tracker.minutes();
  row.heightMm = reading.heightMm;
  row.growthPct = test.tracker.hasBaseline() ? test.tracker.growthPct() : NAN;
  row.doughC = reading.doughC;
  row.ambientC = reading.ambientC;
  row.humidityPct = reading.humidityPct;
  row.distanceMm = reading.distanceMm;
  row.fridge = test.tracker.inFridge();
  const size_t n = csvRow(line, sizeof(line), row);
  ok = ok && n > 0 && file.write(reinterpret_cast<uint8_t*>(line), n) == n;
  file.flush();
  // write() puo' restare in memoria: l'errore vero si vede dopo il flush.
  ok = ok && file.getWriteError() == 0;
  file.close();
  if (!ok) failed();
  return ok;
}

void SdArchive::finish(const DoughTest& test) {
  if (!ready_) return;
  char path[56];
  csvPath(test, path, sizeof(path));
  File file = SD.open(path, FILE_APPEND);
  if (!file) return;
  char result[96];
  test.tracker.result(result, sizeof(result));
  file.printf("\r\nrisultato;%s\r\n", result);
  file.close();
}

uint64_t SdArchive::freeBytes() const {
  return ready_ ? SD.totalBytes() - SD.usedBytes() : 0;
}

void SdArchive::forEachFile(
    const std::function<void(const char*, size_t)>& visit) {
  if (!ready_) return;
  File directory = SD.open(Config::CSV_DIRECTORY);
  if (!directory || !directory.isDirectory()) {
    failed();
    return;
  }
  for (File entry = directory.openNextFile(); entry;
       entry = directory.openNextFile()) {
    const char* name = baseName(entry.name());
    if (!entry.isDirectory() && strstr(name, ".csv") != nullptr && name[0] != '.') {
      visit(name, entry.size());
    }
    entry.close();
  }
  directory.close();
}

File SdArchive::openFile(const String& name) {
  bool valid = ready_ && name.length() > 4 && name.length() < 48 &&
               name[0] != '.' && name.endsWith(".csv");
  for (size_t i = 0; valid && i < name.length(); ++i) {
    valid = isalnum(static_cast<unsigned char>(name[i])) || name[i] == '-' ||
            name[i] == '_' || name[i] == '.';
  }
  return valid ? SD.open(String(Config::CSV_DIRECTORY) + "/" + name, FILE_READ)
               : File();
}
