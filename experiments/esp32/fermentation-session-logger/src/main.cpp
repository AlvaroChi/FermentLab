#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <sys/time.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <memory>
#include <utility>
#include <time.h>

#include "Config.h"
#include "DeviceSettings.h"
#include "FirmwareInfo.h"
#include "GlassSensors.h"
#include "InfluxUploader.h"
#include "OtaUpdater.h"
#include "PersistentQueue.h"
#include "Rtc.h"
#include "SdArchive.h"
#include "TelemetryRecord.h"
#include "TestStore.h"
#include "WebInterface.h"

// Margine per le pagine JSON: lo stack predefinito di loop() e' 8 KB.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

namespace {

GlassSensors sensors;

// Ogni vaso ha la sua prova, indipendente dalle altre. Viene riscritta su
// flash a ogni misura, cosi' un blackout o un reset non la perdono.
struct Glass {
  bool active = false;
  bool resumeAvailable = false;
  DoughTest test;
};
Glass glasses[Config::MAX_GLASSES];
TestStore testStore;
// Richieste della pagina web, un bit per vaso. Le esegue loop().
uint8_t startRequested = 0;
uint8_t stopRequested = 0;
uint32_t webRequestAtMs = 0;
uint32_t lastReadingMs = 0;
time_t lastMeasurementTimestamp = 0;
bool rtcPresent = false;

char deviceId[32] = {};
bool storageReady = false;
bool telemetryQueueReady = false;
PersistentQueue telemetryQueue;  // memoria interna, quando manca la card
PersistentQueue cardQueue;
SdArchive sdArchive;
InfluxUploader influxUploader;
WebInterface webInterface;
DeviceSettings deviceSettings;
OtaUpdater otaUpdater;
bool wifiReconnectRequested = false;
uint32_t wifiReconfiguredAtMs = 0;
bool wifiJustReconfigured = false;
bool setupApActive = false;
uint32_t wifiOfflineSinceMs = 0;
uint32_t wifiConnectedSinceMs = 0;
char setupApSsid[32] = {};

bool wifiAttemptInProgress = false;
bool wifiWasConnected = false;
bool ntpConfigured = false;
bool ntpReadyReported = false;
bool wifiCredentialsWarningEmitted = false;
uint32_t wifiAttemptStartedMs = 0;
uint32_t nextWifiAttemptMs = 0;
uint32_t wifiRetryDelayMs = Config::WIFI_RETRY_INITIAL_MS;
size_t wifiCredentialIndex = 0;
bool statusLedAvailable = false;
bool statusLedOn = false;
uint8_t statusLedRed = 0;
uint8_t statusLedGreen = 0;
uint8_t statusLedBlue = 0;
esp_reset_reason_t bootResetReason = ESP_RST_UNKNOWN;
// Un crash isolato non deve fermare una prova di due giorni: la scheda riparte
// e continua. Solo dopo tre crash di fila si mette in protezione.
constexpr uint32_t CRASH_MAGIC = 0xF3A7C0DE;
constexpr uint32_t CRASH_LIMIT = 3;
RTC_NOINIT_ATTR uint32_t crashMagic;
RTC_NOINIT_ATTR uint32_t crashCount;
bool safeMode = false;

enum class StatusLedPattern : uint8_t {
  Off,
  Solid,
  FastBlink,
  SlowBlink,
  DoubleBlink,
  Heartbeat,
};

struct StatusLedState {
  StatusLedPattern pattern;
  uint8_t red;
  uint8_t green;
  uint8_t blue;
};

const char* resetReasonText(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON:
      return "POWERON";
    case ESP_RST_EXT:
      return "EXTERNAL";
    case ESP_RST_SW:
      return "SOFTWARE";
    case ESP_RST_PANIC:
      return "PANIC";
    case ESP_RST_INT_WDT:
      return "INT_WDT";
    case ESP_RST_TASK_WDT:
      return "TASK_WDT";
    case ESP_RST_WDT:
      return "WDT";
    case ESP_RST_DEEPSLEEP:
      return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:
      return "BROWNOUT";
    case ESP_RST_SDIO:
      return "SDIO";
    default:
      return "UNKNOWN";
  }
}

void printJsonFloat(Print& output, float value, uint8_t decimals = 3) {
  if (isnan(value) || isinf(value)) {
    output.print(F("null"));
  } else {
    output.print(value, decimals);
  }
}

void emitEvent(const char* type, const char* code) {
  Serial.print(F("{\"schema\":\"fermentlab.event.v1\",\"type\":\""));
  Serial.print(type);
  Serial.print(F("\",\"device_id\":\""));
  Serial.print(deviceId);
  Serial.print(F("\",\"code\":\""));
  Serial.print(code);
  Serial.println(F("\"}"));
}

void writeStatusLedRaw(bool on, uint8_t red = 0, uint8_t green = 0,
                       uint8_t blue = 0) {
  if (!statusLedAvailable) {
    return;
  }
  if (Config::STATUS_LED_IS_NEOPIXEL) {
    if (on) {
      neopixelWrite(Config::STATUS_LED_PIN, red, green, blue);
    } else {
      neopixelWrite(Config::STATUS_LED_PIN, 0, 0, 0);
    }
    return;
  }
  const uint8_t level =
      on == Config::STATUS_LED_ACTIVE_HIGH ? HIGH : LOW;
  digitalWrite(Config::STATUS_LED_PIN, level);
}

void setStatusLed(bool on, uint8_t red, uint8_t green, uint8_t blue) {
  if (!statusLedAvailable ||
      (statusLedOn == on && (!on || (statusLedRed == red &&
                                    statusLedGreen == green &&
                                    statusLedBlue == blue)))) {
    return;
  }
  statusLedOn = on;
  statusLedRed = on ? red : 0;
  statusLedGreen = on ? green : 0;
  statusLedBlue = on ? blue : 0;
  if (on) {
    writeStatusLedRaw(true, red, green, blue);
  } else {
    writeStatusLedRaw(false);
  }
}

void initializeStatusLed() {
  if (Config::STATUS_LED_PIN < 0) {
    statusLedAvailable = false;
    return;
  }
  if (!Config::STATUS_LED_IS_NEOPIXEL) {
    pinMode(Config::STATUS_LED_PIN, OUTPUT);
  }
  statusLedAvailable = true;
  writeStatusLedRaw(false);
}

bool patternLevel(StatusLedPattern pattern, uint32_t nowMs) {
  const uint32_t phaseMs = nowMs % 2000UL;
  switch (pattern) {
    case StatusLedPattern::Off:
      return false;
    case StatusLedPattern::Solid:
      return true;
    case StatusLedPattern::FastBlink:
      return (phaseMs % 200UL) < 100UL;
    case StatusLedPattern::SlowBlink:
      return phaseMs < 700UL;
    case StatusLedPattern::DoubleBlink:
      return phaseMs < 120UL || (phaseMs >= 260UL && phaseMs < 380UL);
    case StatusLedPattern::Heartbeat:
      return phaseMs < 70UL;
  }
  return false;
}

bool anyActive() {
  return std::any_of(std::begin(glasses), std::end(glasses),
                     [](const Glass& glass) { return glass.active; });
}

StatusLedState currentStatusLedState() {
  // In frigo il Wi-Fi puo' sparire e il NAS puo' essere spento: non sono
  // errori. Rosso solo se la prova e' davvero in pericolo.
  bool found = false;
  bool activeBlind = false;
  for (size_t g = 0; g < sensors.count(); ++g) {
    const bool sees = sensors.heightSensor(g) != HeightSensor::Missing;
    found = found || sees;
    activeBlind = activeBlind || (glasses[g].active && !sees);
  }
  const bool errorActive = !storageReady || !found || activeBlind || safeMode;
  if (errorActive) {
    return {StatusLedPattern::FastBlink, 24, 0, 0};
  }
  if (anyActive()) {
    return {StatusLedPattern::SlowBlink, 24, 7, 0};
  }
  return {StatusLedPattern::Heartbeat, 0, 10, 24};
}

void updateStatusLed() {
  if (!statusLedAvailable) {
    return;
  }
  const StatusLedState state = currentStatusLedState();
  setStatusLed(patternLevel(state.pattern, millis()), state.red, state.green,
               state.blue);
}

void showOneShotReadingLed() {
  // Keep the LED green for the duration of the synchronous test acquisition.
  setStatusLed(true, 0, 24, 0);
}

bool mountLittleFsSafely() {
  Preferences preferences;
  const bool preferencesReady = preferences.begin("fermentlab", false);
  // The filesystem counts as initialized only for the partition it was
  // created on: after a partition table change (OTA layout) the new area is
  // formatted once. Devices without "fs-addr" used the default table.
  const esp_partition_t* fsPartition = esp_partition_find_first(
      ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  const uint32_t fsAddress = fsPartition != nullptr ? fsPartition->address : 0;
  const bool previouslyInitialized =
      preferencesReady && preferences.getBool("fs-ready", false) &&
      preferences.getUInt("fs-addr", Config::LEGACY_FS_PARTITION_ADDRESS) ==
          fsAddress;

  bool mounted = LittleFS.begin(false);
  if (!mounted && preferencesReady && !previouslyInitialized) {
    // A factory-new ESP32 has an erased, unformatted data partition. Format
    // only once, before a successful filesystem has ever been recorded in
    // NVS. A later mount failure is treated as recoverable corruption and is
    // never formatted automatically.
    emitEvent("status", "LITTLEFS_FIRST_BOOT_FORMAT");
    mounted = LittleFS.format() && LittleFS.begin(false);
  }
  if (mounted && preferencesReady) {
    preferences.putBool("fs-ready", true);
    preferences.putUInt("fs-addr", fsAddress);
  }
  if (preferencesReady) preferences.end();
  return mounted;
}

void initializeDeviceId() {
  const uint64_t chipId = ESP.getEfuseMac();
  snprintf(deviceId, sizeof(deviceId), "ESP32-%012llX",
           static_cast<unsigned long long>(chipId & 0xFFFFFFFFFFFFULL));
}

bool wifiCredentialAvailable(size_t index) {
  return deviceSettings.wifiAvailable(index);
}

bool wifiCredentialsAvailable() { return deviceSettings.anyWifiAvailable(); }

bool selectNextWifiCredential() {
  const size_t count = deviceSettings.wifiSlots();
  const size_t previous = wifiCredentialIndex;
  for (size_t offset = 1; offset <= count; ++offset) {
    const size_t candidate = (previous + offset) % count;
    if (wifiCredentialAvailable(candidate)) {
      wifiCredentialIndex = candidate;
      return candidate <= previous;
    }
  }
  return true;
}

void selectFirstAvailableWifiCredential() {
  if (wifiCredentialAvailable(wifiCredentialIndex)) return;
  for (size_t index = 0; index < deviceSettings.wifiSlots(); ++index) {
    if (wifiCredentialAvailable(index)) {
      wifiCredentialIndex = index;
      return;
    }
  }
}

void ensureWebInterface() {
  if (webInterface.running()) return;
  if (!webInterface.begin()) return;
  emitEvent("status", "WEB_INTERFACE_READY");
  if (!webInterface.mdnsReady()) {
    emitEvent("error", "MDNS_START_FAILED");
  }
  Serial.print(F("{\"schema\":\"fermentlab.event.v1\",\"type\":\"web_ready\",\"device_id\":\""));
  Serial.print(deviceId);
  Serial.print(F("\",\"url\":\"http://"));
  Serial.print(WiFi.status() == WL_CONNECTED ? WiFi.localIP()
                                             : WiFi.softAPIP());
  Serial.print(F("\",\"mdns_url\":\"http://"));
  Serial.print(Config::WEB_HOSTNAME);
  Serial.println(F(".local\"}"));
}

// Setup access point: opened when no network is configured or the configured
// ones have been unreachable for a while, so the settings page stays
// reachable from a phone. Closed again once the station is back and nobody
// is connected to the access point.
void startSetupAccessPoint() {
  if (setupApActive) return;
  snprintf(setupApSsid, sizeof(setupApSsid), "%s-%s",
           Config::SETUP_AP_SSID_PREFIX,
           deviceId + std::strlen(deviceId) - 4);
  WiFi.mode(WIFI_AP_STA);
  if (WiFi.softAP(setupApSsid, Config::SETUP_AP_PASSWORD)) {
    setupApActive = true;
    emitEvent("warning", "SETUP_AP_STARTED");
    Serial.print(F("{\"schema\":\"fermentlab.event.v1\",\"type\":\"setup_ap\",\"ssid\":\""));
    Serial.print(setupApSsid);
    Serial.print(F("\",\"url\":\"http://"));
    Serial.print(WiFi.softAPIP());
    Serial.println(F("/\"}"));
  } else {
    emitEvent("error", "SETUP_AP_FAILED");
  }
}

void stopSetupAccessPoint() {
  if (!setupApActive) return;
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  setupApActive = false;
  emitEvent("status", "SETUP_AP_STOPPED");
}

void serviceConnectivity() {
  const uint32_t now = millis();

  if (wifiReconnectRequested) {
    wifiReconnectRequested = false;
    wifiJustReconfigured = true;
    wifiReconfiguredAtMs = now;
    emitEvent("status", "WIFI_RECONFIGURED");
    WiFi.disconnect();
    wifiWasConnected = false;
    wifiAttemptInProgress = false;
    wifiCredentialIndex = 0;
    wifiRetryDelayMs = Config::WIFI_RETRY_INITIAL_MS;
    nextWifiAttemptMs = now;
    wifiCredentialsWarningEmitted = false;
  }

  if (!wifiCredentialsAvailable()) {
    if (!wifiCredentialsWarningEmitted) {
      emitEvent("error", "WIFI_CREDENTIALS_MISSING");
      wifiCredentialsWarningEmitted = true;
    }
    startSetupAccessPoint();
    if (setupApActive) ensureWebInterface();
    return;
  }

  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiWasConnected) {
      emitEvent("status", "WIFI_CONNECTED");
      wifiWasConnected = true;
      wifiAttemptInProgress = false;
      wifiRetryDelayMs = Config::WIFI_RETRY_INITIAL_MS;
      ntpConfigured = false;
      wifiConnectedSinceMs = now;
    }
    if (setupApActive && WiFi.softAPgetStationNum() == 0 &&
        now - wifiConnectedSinceMs >= Config::SETUP_AP_CLOSE_AFTER_MS) {
      stopSetupAccessPoint();
    }
    ensureWebInterface();
    if (!ntpConfigured) {
      configTzTime(Config::TIMEZONE, Config::NTP_SERVER_1,
                   Config::NTP_SERVER_2);
      emitEvent("status", "NTP_SYNCHRONIZING");
      ntpConfigured = true;
    }
    if (!ntpReadyReported && time(nullptr) >= Config::MIN_VALID_EPOCH) {
      emitEvent("status", "NTP_SYNCHRONIZED");
      rtcPresent = rtcWrite(time(nullptr));
      ntpReadyReported = true;
    }
    return;
  }

  if (wifiWasConnected) {
    emitEvent("error", "WIFI_DISCONNECTED");
    wifiWasConnected = false;
    wifiAttemptInProgress = false;
    nextWifiAttemptMs = now;
    wifiOfflineSinceMs = now;
  }
  if (!setupApActive &&
      now - wifiOfflineSinceMs >= Config::SETUP_AP_AFTER_OFFLINE_MS) {
    startSetupAccessPoint();
  }
  if (setupApActive) {
    ensureWebInterface();
  } else {
    webInterface.stop();
  }

  if (wifiAttemptInProgress) {
    if (now - wifiAttemptStartedMs < Config::WIFI_TIMEOUT_MS) {
      return;
    }
    emitEvent("error", "WIFI_TIMEOUT");
    WiFi.disconnect();
    wifiAttemptInProgress = false;
    const bool completedCycle = selectNextWifiCredential();
    nextWifiAttemptMs =
        !completedCycle  ? now
        : setupApActive ? now + Config::WIFI_RETRY_WITH_AP_MS
                        : now + wifiRetryDelayMs;
    if (completedCycle) {
      wifiRetryDelayMs = std::min(wifiRetryDelayMs * 2,
                                  Config::WIFI_RETRY_MAX_MS);
    }
    return;
  }

  if (static_cast<int32_t>(now - nextWifiAttemptMs) < 0) {
    return;
  }
  // Con un telefono collegato alla rete della scheda non si cerca altro Wi-Fi:
  // cadrebbe la pagina. Tranne subito dopo aver cambiato le impostazioni.
  if (wifiJustReconfigured && now - wifiReconfiguredAtMs > 120000UL) {
    wifiJustReconfigured = false;
  }
  if (setupApActive && !wifiJustReconfigured && WiFi.softAPgetStationNum() > 0) {
    return;
  }
  WiFi.mode(setupApActive ? WIFI_AP_STA : WIFI_STA);
  WiFi.setHostname(Config::WEB_HOSTNAME);
  selectFirstAvailableWifiCredential();
  WiFi.begin(deviceSettings.wifiSsid(wifiCredentialIndex).c_str(),
             deviceSettings.wifiPassword(wifiCredentialIndex).c_str());
  wifiAttemptInProgress = true;
  wifiAttemptStartedMs = now;
  emitEvent("status", "WIFI_CONNECTING");
}

bool formatLocalTime(time_t timestamp, char* iso, size_t isoSize,
                     char* dateCompact = nullptr,
                     size_t dateCompactSize = 0,
                     char* timeCompact = nullptr,
                     size_t timeCompactSize = 0) {
  struct tm localTime = {};
  if (localtime_r(&timestamp, &localTime) == nullptr) {
    return false;
  }

  char dateTime[24] = {};
  char offset[8] = {};
  if (strftime(dateTime, sizeof(dateTime), "%Y-%m-%dT%H:%M:%S",
               &localTime) == 0 ||
      strftime(offset, sizeof(offset), "%z", &localTime) == 0 ||
      std::strlen(offset) != 5) {
    return false;
  }
  snprintf(iso, isoSize, "%s%c%c%c:%c%c", dateTime, offset[0], offset[1],
           offset[2], offset[3], offset[4]);

  if (dateCompact != nullptr && dateCompactSize > 0) {
    strftime(dateCompact, dateCompactSize, "%Y%m%d", &localTime);
  }
  if (timeCompact != nullptr && timeCompactSize > 0) {
    strftime(timeCompact, timeCompactSize, "%H%M%S", &localTime);
  }
  return true;
}

// InfluxDB e' facoltativo: se non e' configurato non si accoda nulla. Con la
// card l'arretrato non ha limiti pratici; senza, si ferma prima di riempire la
// memoria che serve alle prove.
void queueTelemetry(const String& line) {
  if (safeMode || !deviceSettings.anyInfluxConfigured()) return;
  if (cardQueue.ready()) {
    if (cardQueue.enqueue(line)) return;
    sdArchive.failed();
  }
  if (!telemetryQueueReady ||
      LittleFS.totalBytes() - LittleFS.usedBytes() <
          Config::STORAGE_RESERVE_BYTES ||
      !telemetryQueue.enqueue(line)) {
    emitEvent("error", "TELEMETRY_QUEUE_WRITE_FAILED");
  }
}

// Tiene allineato chi usa la card con la presenza della card.
void serviceCard() {
  sdArchive.service();
  if (sdArchive.justMounted()) {
    sensors.reserveSdPins();
    testStore.setCard(&sdArchive.filesystem());
    cardQueue.begin(sdArchive.filesystem());
    emitEvent("status", "SD_READY");
  } else if (!sdArchive.ready() && cardQueue.ready()) {
    testStore.setCard(nullptr);
    cardQueue.end();
    emitEvent("error", "SD_LOST");
  }
}

void measureGlass(size_t index) {
  DoughTest& test = glasses[index].test;
  const GlassReading reading = sensors.read(index);

  // Il tempo viene dall'orologio, non da millis(): resta giusto dopo un reset.
  const time_t now = time(nullptr);
  const uint32_t elapsedS =
      now > static_cast<time_t>(test.startEpoch)
          ? static_cast<uint32_t>(now - test.startEpoch)
          : 0;
  const uint32_t sequence = test.sequence++;
  test.tracker.add(elapsedS / 60, reading.heightMm, reading.doughC,
                   reading.ambientC);
  const bool onCard = sdArchive.append(test, reading, deviceId, now);
  if (!testStore.saveActive(test) && !onCard) {
    emitEvent("error", "TEST_SAVE_FAILED");
  }

  Serial.print(F("{\"schema\":\"fermentlab.measurement.v1\",\"type\":\"measurement\",\"session_id\":\""));
  Serial.print(test.sessionId);
  Serial.print(F("\",\"vessel\":"));
  Serial.print(index + 1);
  Serial.print(F(",\"sequence\":"));
  Serial.print(sequence);
  Serial.print(F(",\"elapsed_ms\":"));
  Serial.print(elapsedS * 1000UL);
  Serial.print(F(",\"ambient_temperature_c\":"));
  printJsonFloat(Serial, reading.ambientC);
  Serial.print(F(",\"dough_temperature_c\":"));
  printJsonFloat(Serial, reading.doughC);
  Serial.print(F(",\"dough_height_mm\":"));
  printJsonFloat(Serial, reading.heightMm);
  Serial.println(F("}"));

  // La ricetta parte con la prima misura e non allo START, dove le scritture
  // su flash facevano resettare la scheda.
  if (sequence == 0) queueTelemetry(recipeToInfluxLineProtocol(deviceId, test));
  TelemetryRecord record;
  record.deviceId = deviceId;
  record.sessionId = test.sessionId;
  record.glass = index;
  record.sequence = sequence;
  record.timestamp = now;
  record.elapsedMs = elapsedS * 1000UL;
  record.doughTemperatureC = reading.doughC;
  record.ambientTemperatureC = reading.ambientC;
  record.humidityPercent = reading.humidityPct;
  record.distanceMm = reading.distanceMm;
  record.doughHeightMm = reading.heightMm;
  queueTelemetry(toInfluxLineProtocol(record));
  lastMeasurementTimestamp = now;
}

void measureActiveGlasses() {
  // Da qui in poi le sonde restano abbinate ai vasi come sono adesso.
  sensors.keepProbeAssignment();
  for (size_t g = 0; g < Config::MAX_GLASSES; ++g) {
    if (glasses[g].active) measureGlass(g);
  }
}

// Fa arrivare la prossima misura tra pochi secondi, dal ciclo normale.
void measureSoon() {
  lastReadingMs = millis() - Config::READING_INTERVAL_S * 1000UL +
                  Config::FIRST_READING_DELAY_MS;
}

const char* boardBlocker() {
  if (safeMode) {
    return "La scheda si è riavviata troppe volte. Staccala dalla corrente e riattaccala.";
  }
  if (!storageReady) return "La memoria della scheda non risponde.";
  return nullptr;
}

const char* glassBlocker(size_t index) {
  if (boardBlocker() != nullptr) return boardBlocker();
  if (index >= sensors.count()) return "Questo vaso non c'è.";
  if (sensors.heightSensor(index) == HeightSensor::Missing) {
    return "Non trovo il sensore di altezza di questo vaso. Controlla il cavo.";
  }
  return nullptr;
}

void startGlass(size_t index, time_t now) {
  Glass& glass = glasses[index];
  if (glass.active || glassBlocker(index) != nullptr) return;
  char iso[40] = {};
  char date[9] = {};
  char clock[7] = {};
  if (!formatLocalTime(now, iso, sizeof(iso), date, sizeof(date), clock,
                       sizeof(clock))) {
    return;
  }
  glass.test.begin(index, testStore.recipe(index), static_cast<uint32_t>(now));
  snprintf(glass.test.sessionId, sizeof(glass.test.sessionId), "%s-%s-%s-V%u",
           date, clock, deviceId, static_cast<unsigned>(index + 1));
  testStore.forgetLabels(index);
  glass.resumeAvailable = false;
  glass.active = true;
  // Niente scritture su flash qui (vedi README, "Da non toccare").
  Serial.print(F("{\"schema\":\"fermentlab.session.v1\",\"type\":\"session_start\",\"session_id\":\""));
  Serial.print(glass.test.sessionId);
  Serial.println(F("\"}"));
}

void stopGlass(size_t index) {
  Glass& glass = glasses[index];
  if (!glass.active) return;
  glass.active = false;
  Serial.print(F("{\"schema\":\"fermentlab.session.v1\",\"type\":\"session_end\",\"session_id\":\""));
  Serial.print(glass.test.sessionId);
  Serial.println(F("\"}"));
  if (glass.test.tracker.hasBaseline()) sdArchive.finish(glass.test);
  // La prova attiva si cancella solo dopo averla messa nell'archivio.
  if (!glass.test.tracker.hasBaseline() || testStore.archive(glass.test)) {
    testStore.clearActive(index);
  } else {
    emitEvent("error", "TEST_ARCHIVE_FAILED");
  }
}

void serviceTests() {
  if ((startRequested || stopRequested) && millis() - webRequestAtMs >= 120UL) {
    const time_t now = time(nullptr);  // la stessa ora per chi parte insieme
    for (size_t g = 0; g < Config::MAX_GLASSES; ++g) {
      if (stopRequested & (1U << g)) stopGlass(g);
      if (startRequested & (1U << g)) startGlass(g, now);
    }
    if (startRequested) measureSoon();
    startRequested = 0;
    stopRequested = 0;
  }

  if (time(nullptr) >= Config::MIN_VALID_EPOCH) {
    for (Glass& glass : glasses) {
      if (!glass.resumeAvailable) continue;
      glass.resumeAvailable = false;
      glass.active = true;
      measureSoon();
      emitEvent("status", "SESSION_RESUMED");
    }
  }

  if (anyActive() &&
      millis() - lastReadingMs >= Config::READING_INTERVAL_S * 1000UL) {
    measureActiveGlasses();
    lastReadingMs = millis();
  }
}

void setTime(JsonObject out, const char* key, time_t timestamp) {
  char iso[40] = {};
  if (timestamp >= Config::MIN_VALID_EPOCH &&
      formatLocalTime(timestamp, iso, sizeof(iso))) {
    out[key] = iso;
  } else {
    out[key] = nullptr;
  }
}

void setText(JsonObject out, const char* key, const String& text) {
  if (text.length() > 0) {
    out[key] = text;
  } else {
    out[key] = nullptr;
  }
}

String toText(const JsonDocument& doc) {
  String out;
  serializeJson(doc, out);
  return out;
}

size_t pendingTelemetry() {
  return telemetryQueue.pendingRecords() + cardQueue.pendingRecords();
}

String webStatusJson() {
  JsonDocument doc;
  JsonObject out = doc.to<JsonObject>();
  out["device_id"] = deviceId;
  out["board_profile"] = Config::BOARD_PROFILE;
  out["reset_reason"] = resetReasonText(bootResetReason);
  out["safe_mode"] = safeMode;
  out["free_heap_bytes"] = ESP.getFreeHeap();
  out["uptime_s"] = millis() / 1000UL;
  setTime(out, "timestamp", time(nullptr));
  setTime(out, "last_measurement_at", lastMeasurementTimestamp);
  out["rtc_present"] = rtcPresent;
  out["storage_ready"] = storageReady;
  out["session_active"] = anyActive();
  out["mux_present"] = sensors.muxPresent();
  out["sda_gpio"] = sensors.sdaPin();
  out["scl_gpio"] = sensors.sclPin();
  out["probe_gpio"] = sensors.probePin();
  out["ip"] = WiFi.localIP().toString();
  out["rssi_dbm"] = WiFi.RSSI();
  out["wifi_ssid"] = WiFi.status() == WL_CONNECTED ? WiFi.SSID() : String();
  out["setup_ap_active"] = setupApActive;
  out["setup_ap_ssid"] = setupApActive ? setupApSsid : "";
  out["influx_configured"] = deviceSettings.anyInfluxConfigured();
  out["queue_records"] = pendingTelemetry();
  out["sd_ready"] = sdArchive.ready();

  out["firmware_version"] = FirmwareInfo::VERSION;
  out["firmware_build"] = FirmwareInfo::BUILD;
  out["firmware_install_method"] = otaUpdater.installMethod();
  setTime(out, "firmware_installed_at", otaUpdater.installedAt());
  setText(out, "firmware_previous_version", otaUpdater.previousVersion());
  out["firmware_pending_verify"] = otaUpdater.pendingVerify();
  out["ota_auto"] = deviceSettings.otaAutomatic() && !otaUpdater.developmentBuild();
  out["ota_development_build"] = otaUpdater.developmentBuild();
  out["ota_check_pending"] = otaUpdater.manualPending();
  setTime(out, "ota_last_check_at", otaUpdater.lastCheckAt());
  setText(out, "ota_last_result", otaUpdater.lastResult());
  setText(out, "ota_latest_version", otaUpdater.latestVersion());
  return toText(doc);
}

String saveDeviceSettingsFromWeb(const String& body) {
  bool wifiChanged = false;
  const String reply = deviceSettings.applyFromJson(body, wifiChanged);
  if (wifiChanged) {
    wifiReconnectRequested = true;
  }
  return reply;
}

String requestOtaCheckFromWeb() {
  otaUpdater.requestCheck();
  if (anyActive()) {
    return F("{\"ok\":false,\"message\":\"C'è una prova in corso: l'aggiornamento si fa quando finisce.\"}");
  }
  return F("{\"ok\":true,\"message\":\"Controllo aggiornamenti avviato.\"}");
}

String webReply(bool ok, const char* message) {
  JsonDocument doc;
  doc["ok"] = ok;
  doc["message"] = message;
  String out;
  serializeJson(doc, out);
  return out;
}

void setNumber(JsonObject target, const char* key, float value) {
  if (std::isfinite(value)) {
    target[key] = std::round(value * 10.0f) / 10.0f;
  } else {
    target[key] = nullptr;
  }
}

// Le parti comuni tra la prova in corso e quelle fatte.
void describeTest(JsonObject out, const DoughTest& test, bool withCurve) {
  const DoughTracker& tracker = test.tracker;
  char text[160] = {};
  out["id"] = test.id();
  out["inizio"] = test.startEpoch;
  out["vaso"] = test.glass + 1;
  test.recipe.toJson(out["ricetta"].to<JsonObject>());
  out["minuti"] = tracker.minutes();
  tracker.result(text, sizeof(text));
  out["risultato"] = text;  // il documento copia il testo
  if (!withCurve) return;

  JsonArray phases = out["fasi"].to<JsonArray>();
  for (size_t i = 0; i < tracker.phaseTotal(); ++i) {
    const PhaseSummary phase = tracker.phase(i);
    JsonObject item = phases.add<JsonObject>();
    item["frigo"] = phase.fridge;
    item["da"] = phase.startMin;
    item["a"] = phase.endMin;
    setNumber(item, "crescita", phase.gainPct);
    setNumber(item, "gradi", phase.doughTempC);
  }
  out["passo"] = tracker.curveStepMin();
  JsonArray curve = out["curva"].to<JsonArray>();
  for (size_t i = 0; i < tracker.curveSize(); ++i) {
    const float growth = tracker.curveGrowth(i);
    if (std::isfinite(growth)) {
      curve.add(static_cast<int>(std::lround(growth)));
    } else {
      curve.add(nullptr);
    }
  }
}

// Tutti i vasi in un colpo: la pagina passa dall'uno all'altro senza aspettare.
String glassesJson() {
  JsonDocument doc;
  doc["versione"] = FirmwareInfo::VERSION;
  doc["ora"] = time(nullptr) >= Config::MIN_VALID_EPOCH;
  // null = questa scheda la card non la prevede.
  if (sdArchive.allowed()) {
    doc["card"] = sdArchive.ready();
  } else {
    doc["card"] = nullptr;
  }
  JsonArray list = doc["vasi"].to<JsonArray>();
  for (size_t g = 0; g < sensors.count(); ++g) {
    const Glass& glass = glasses[g];
    JsonObject item = list.add<JsonObject>();
    item["vaso"] = g + 1;
    item["attiva"] = glass.active;
    item["tarato"] = sensors.tared(g);
    setNumber(item, "impasto", sensors.doughTemperature(g));
    if (!glass.active) {
      if (glassBlocker(g) != nullptr) {
        item["blocco"] = glassBlocker(g);
      } else {
        item["blocco"] = nullptr;
      }
      item["riprende"] = glass.resumeAvailable;
      testStore.recipe(g).toJson(item["ricetta"].to<JsonObject>());
      continue;
    }
    describeTest(item["prova"].to<JsonObject>(), glass.test, true);
    const DoughTracker& tracker = glass.test.tracker;
    char text[160] = {};
    tracker.sentence(text, sizeof(text));
    item["frase"] = text;
    item["frigo"] = tracker.inFridge();
    if (tracker.hasBaseline()) {
      item["crescita"] = static_cast<int>(std::lround(tracker.growthPct()));
    } else {
      item["crescita"] = nullptr;
    }
  }
  return toText(doc);
}

// Misura dal vivo di tutti i vasi, per tarare e abbinare le sonde.
String sensorsJson() {
  showOneShotReadingLed();
  JsonDocument doc;
  JsonArray list = doc["vasi"].to<JsonArray>();
  for (size_t g = 0; g < sensors.count(); ++g) {
    const GlassReading reading = sensors.read(g);
    JsonObject item = list.add<JsonObject>();
    const HeightSensor type = sensors.heightSensor(g);
    item["sensore"] = type == HeightSensor::VL53L4CD_  ? "VL53L4CD"
                      : type == HeightSensor::VL53L0X_ ? "VL53L0X"
                                                       : "";
    item["attiva"] = glasses[g].active;
    item["tarato"] = sensors.tared(g);
    setNumber(item, "altezza", reading.heightMm);
    setNumber(item, "distanza", reading.distanceMm);
    setNumber(item, "ambiente", reading.ambientC);
    setNumber(item, "umidita", reading.humidityPct);
    item["sonda"] = sensors.probeOf(g);
  }
  JsonArray probes = doc["sonde"].to<JsonArray>();
  for (size_t p = 0; p < sensors.probeCount(); ++p) {
    setNumber(probes.add<JsonObject>(), "gradi", sensors.probeTemperature(p));
  }
  doc["abbinate"] = sensors.probesConfirmed();
  updateStatusLed();
  return toText(doc);
}

// glass: numero del vaso come lo vede la persona, da 1.
String tareFromWeb(uint32_t glass) {
  if (glass < 1 || glass > sensors.count()) return webReply(false, "Questo vaso non c'è.");
  if (glasses[glass - 1].active) {
    return webReply(false, "C'è una prova in corso in questo vaso.");
  }
  return sensors.tare(glass - 1)
             ? webReply(true, "Vaso tarato.")
             : webReply(false, "Tara non riuscita: vaso vuoto, un foglio di carta sul fondo e il sensore al suo posto.");
}

String assignProbeFromWeb(uint32_t glass, uint32_t probe) {
  if (anyActive()) return webReply(false, "Prima finisci le prove in corso.");
  return glass >= 1 && sensors.assignProbe(glass - 1, probe)
             ? webReply(true, "Sonda abbinata.")
             : webReply(false, "Non riesco ad abbinare la sonda.");
}

String pastTestsJson(uint64_t before) {
  JsonDocument doc;
  JsonArray list = doc.to<JsonArray>();
  testStore.forEach(before, Config::PAST_TESTS_PAGE, [&](const DoughTest& test) {
    describeTest(list.add<JsonObject>(), test, false);
  });
  String out;
  serializeJson(doc, out);
  return out;
}

String pastTestJson(uint64_t id) {
  std::unique_ptr<DoughTest> test(new DoughTest);
  if (!testStore.load(id, *test)) return webReply(false, "Prova non trovata.");
  JsonDocument doc;
  describeTest(doc.to<JsonObject>(), *test, true);
  String out;
  serializeJson(doc, out);
  return out;
}

String deletePastTest(uint64_t id) {
  return testStore.remove(id) ? webReply(true, "Prova eliminata.")
                              : webReply(false, "Prova non trovata.");
}

String saveRecipeFromWeb(uint32_t glass, const String& body) {
  if (glass < 1 || glass > sensors.count()) return webReply(false, "Questo vaso non c'è.");
  if (glasses[glass - 1].active) {
    return webReply(false, "C'è già una prova in corso in questo vaso.");
  }
  JsonDocument doc;
  Recipe recipe;
  if (deserializeJson(doc, body) != DeserializationError::Ok ||
      !recipe.fromJson(doc.as<JsonObjectConst>())) {
    return webReply(false, "Ricontrolla i numeri della ricetta.");
  }
  return testStore.saveRecipe(glass - 1, recipe)
             ? webReply(true, "Ricetta salvata.")
             : webReply(false, "Non riesco a salvare la ricetta.");
}

// Senza Internet e senza orologio l'ora la da' il telefono.
bool setClockFromPhone(uint32_t phoneEpoch) {
  if (time(nullptr) >= Config::MIN_VALID_EPOCH) return true;
  if (static_cast<time_t>(phoneEpoch) < Config::MIN_VALID_EPOCH) return false;
  const timeval now = {static_cast<time_t>(phoneEpoch), 0};
  settimeofday(&now, nullptr);
  rtcPresent = rtcWrite(now.tv_sec);
  return true;
}

String clockFromWeb(uint32_t phoneEpoch) {
  return setClockFromPhone(phoneEpoch) ? webReply(true, "Ora impostata.")
                                       : webReply(false, "Ora non valida.");
}

String cardJson() {
  JsonDocument doc;
  doc["card"] = sdArchive.ready();
  doc["liberi_mb"] = static_cast<uint32_t>(sdArchive.freeBytes() / 1048576ULL);
  doc["da_inviare"] = pendingTelemetry();
  doc["influx"] = deviceSettings.anyInfluxConfigured();
  JsonArray files = doc["file"].to<JsonArray>();
  sdArchive.forEachFile([&](const char* name, size_t bytes) {
    JsonObject item = files.add<JsonObject>();
    item["nome"] = String(name);
    item["byte"] = bytes;
  });
  return toText(doc);
}

// mask: bit 0 = vaso 1, bit 1 = vaso 2, bit 2 = vaso 3. O partono tutti o
// nessuno. phoneEpoch: l'ora del telefono, usata solo se la scheda non la sa.
String startFromWeb(uint32_t mask, uint32_t phoneEpoch) {
  if (mask == 0 || mask >= (1U << Config::MAX_GLASSES)) {
    return webReply(false, "Scegli almeno un vaso.");
  }
  for (size_t g = 0; g < Config::MAX_GLASSES; ++g) {
    if (!(mask & (1U << g))) continue;
    const char* reason = glasses[g].active || glasses[g].resumeAvailable
                             ? "c'è già una prova in corso."
                             : glassBlocker(g);
    if (reason != nullptr) {
      return webReply(false, ("Vaso " + String(g + 1) + ": " + reason).c_str());
    }
  }
  if (!setClockFromPhone(phoneEpoch)) {
    return webReply(false, "La scheda non sa che ore sono.");
  }
  startRequested = static_cast<uint8_t>(mask);
  webRequestAtMs = millis();
  return webReply(true, "Avviato.");
}

String stopFromWeb(uint32_t glass) {
  if (glass < 1 || glass > Config::MAX_GLASSES || !glasses[glass - 1].active) {
    return webReply(false, "Nessuna prova in corso in questo vaso.");
  }
  stopRequested |= static_cast<uint8_t>(1U << (glass - 1));
  webRequestAtMs = millis();
  return webReply(true, "Prova finita.");
}

String forceInfluxFlushFromWeb() {
  influxUploader.forceNextAttempt();
  String json = F("{\"ok\":true,\"message\":\"Upload forzato. La coda verrà processata appena possibile.\",\"queue_records\":");
  json += String(pendingTelemetry());
  json += F("}");
  return json;
}

}  // namespace

void setup() {
  Serial.begin(Config::SERIAL_BAUD);
  delay(Config::STARTUP_UPLOAD_GRACE_MS);

  bootResetReason = esp_reset_reason();
  if (crashMagic != CRASH_MAGIC) {
    crashMagic = CRASH_MAGIC;
    crashCount = 0;
  }
  const bool crashed = bootResetReason == ESP_RST_PANIC ||
                       bootResetReason == ESP_RST_INT_WDT ||
                       bootResetReason == ESP_RST_TASK_WDT ||
                       bootResetReason == ESP_RST_WDT;
  crashCount = crashed ? crashCount + 1 : 0;
  safeMode = crashCount >= CRASH_LIMIT;
  if (crashed) emitEvent("warning", safeMode ? "SAFE_MODE" : "CRASH_RECOVERED");

  initializeStatusLed();

  initializeDeviceId();
  const bool settingsReady = deviceSettings.begin();
  emitEvent(settingsReady ? "status" : "error",
            settingsReady ? "DEVICE_SETTINGS_READY" : "DEVICE_SETTINGS_FAILED");
  otaUpdater.begin();
  storageReady = mountLittleFsSafely();
  emitEvent(storageReady ? "status" : "error",
            storageReady ? "LITTLEFS_READY" : "LITTLEFS_MOUNT_FAILED");
  if (storageReady) {
    if (!testStore.begin(LittleFS)) emitEvent("error", "TEST_STORE_FAILED");
    telemetryQueueReady = telemetryQueue.begin(LittleFS);
    emitEvent(telemetryQueueReady ? "status" : "error",
              telemetryQueueReady ? "TELEMETRY_QUEUE_READY"
                                  : "TELEMETRY_QUEUE_FAILED");
    for (size_t g = 0; g < Config::MAX_GLASSES; ++g) {
      glasses[g].resumeAvailable =
          !safeMode && testStore.loadActive(g, glasses[g].test);
      if (glasses[g].resumeAvailable) sensors.requireGlasses(g + 1);
    }
  }
  influxUploader.begin(telemetryQueue, cardQueue, deviceSettings);
  setenv("TZ", Config::TIMEZONE, 1);
  tzset();

  sensors.begin();
  time_t rtcTime = 0;
  if (rtcRead(rtcTime)) {
    rtcPresent = true;
    const timeval now = {rtcTime, 0};
    settimeofday(&now, nullptr);
    emitEvent("status", "TIME_FROM_RTC");
  }

  // Se le sonde stanno sui pin della card (schema KiCad) vincono le sonde.
  sdArchive.begin(sensors.probePin() < Config::SD_SCK_PIN ||
                  sensors.probePin() > Config::SD_CS_PIN);
  serviceCard();

  WebHandlers handlers;
  handlers.glasses = glassesJson;
  handlers.pastTests = pastTestsJson;
  handlers.pastTest = pastTestJson;
  handlers.deletePastTest = deletePastTest;
  handlers.saveRecipe = saveRecipeFromWeb;
  handlers.start = startFromWeb;
  handlers.stop = stopFromWeb;
  handlers.setClock = clockFromWeb;
  handlers.card = cardJson;
  handlers.openCardFile = [](const String& name) { return sdArchive.openFile(name); };
  handlers.status = webStatusJson;
  handlers.sensors = sensorsJson;
  handlers.tare = tareFromWeb;
  handlers.assignProbe = assignProbeFromWeb;
  handlers.flushQueue = forceInfluxFlushFromWeb;
  handlers.settings = []() { return deviceSettings.toPublicJson(); };
  handlers.saveSettings = saveDeviceSettingsFromWeb;
  handlers.checkUpdate = requestOtaCheckFromWeb;
  webInterface.configure(std::move(handlers));

  Serial.print(F("{\"schema\":\"fermentlab.event.v1\",\"type\":\"ready\",\"device_id\":\""));
  Serial.print(deviceId);
  Serial.print(F("\",\"board_profile\":\""));
  Serial.print(Config::BOARD_PROFILE);
  Serial.print(F("\",\"firmware_version\":\""));
  Serial.print(FirmwareInfo::VERSION);
  Serial.print(F("\",\"firmware_build\":\""));
  Serial.print(FirmwareInfo::BUILD);
  Serial.print(F("\",\"settings_source\":\""));
  Serial.print(deviceSettings.source());
  Serial.print(F("\",\"vessels\":"));
  Serial.print(sensors.count());
  Serial.print(F(",\"sda_gpio\":"));
  Serial.print(sensors.sdaPin());
  Serial.print(F(",\"scl_gpio\":"));
  Serial.print(sensors.sclPin());
  Serial.print(F(",\"ds18b20_gpio\":"));
  Serial.print(sensors.probePin());
  Serial.println(F("}"));
}

void loop() {
  serviceConnectivity();
  sensors.service();
  serviceCard();
  webInterface.tick();

  serviceTests();

  // Dieci minuti senza crash: i precedenti non contano piu'.
  if (crashCount > 0 && !safeMode && millis() > 600000UL) crashCount = 0;

  {
    const InfluxUploadEvent uploadEvent = influxUploader.tick();
    if (uploadEvent == InfluxUploadEvent::Sent) {
      emitEvent("status", "INFLUX_BATCH_SENT");
    } else if (uploadEvent == InfluxUploadEvent::Failed) {
      emitEvent("error", "INFLUX_SEND_FAILED");
    } else if (uploadEvent == InfluxUploadEvent::ConfigurationMissing) {
      emitEvent("error", "INFLUX_CONFIGURATION_MISSING");
    }
  }
  if (ntpReadyReported) {
    otaUpdater.onTimeValid(time(nullptr));
  }
  otaUpdater.confirmIfHealthy(webInterface.running());
  {
    const bool networkReady = WiFi.status() == WL_CONNECTED &&
                              time(nullptr) >= Config::MIN_VALID_EPOCH;
    const bool resuming = std::any_of(
        std::begin(glasses), std::end(glasses),
        [](const Glass& glass) { return glass.resumeAvailable; });
    const bool idle = !anyActive() && !resuming && !startRequested;
    otaUpdater.setToken(deviceSettings.githubToken());
    otaUpdater.service(networkReady, idle, deviceSettings.otaAutomatic());
  }
  updateStatusLed();
  delay(2);
}
