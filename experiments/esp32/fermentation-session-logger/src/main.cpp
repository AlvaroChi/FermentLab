#include <Arduino.h>
#include <ArduinoJson.h>
#include <DallasTemperature.h>
#include <LittleFS.h>
#include <OneWire.h>
#include <Preferences.h>
#include <VL53L0X.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <sys/time.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>
#include <time.h>

#include "Config.h"
#include "DeviceSettings.h"
#include "FirmwareInfo.h"
#include "InfluxUploader.h"
#include "OtaUpdater.h"
#include "PersistentQueue.h"
#include "TelemetryRecord.h"
#include "TestStore.h"
#include "WebInterface.h"

// Margine per le pagine JSON: lo stack predefinito di loop() e' 8 KB.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

namespace {

VL53L0X distanceSensor;
OneWire doughOneWire(Config::DS18B20_PIN);
DallasTemperature doughSensor(&doughOneWire);
DeviceAddress doughSensorAddress = {};
bool distanceSensorReady = false;
bool ambientSensorReady = false;
bool doughSensorReady = false;
bool doughConversionPending = false;
uint32_t doughConversionStartedMs = 0;
float lastDoughTemperatureC = NAN;
uint8_t ambientSensorAddress = Config::SHT3X_DEFAULT_I2C_ADDRESS;

// La prova in corso. Viene riscritta su flash a ogni misura, cosi' un blackout
// o un reset non la perdono: si riparte da dov'era.
bool sessionActive = false;
DoughTest currentTest;
TestStore testStore;
bool startRequested = false;
bool stopRequested = false;
uint32_t webRequestAtMs = 0;
uint32_t lastReadingMs = 0;
time_t lastMeasurementTimestamp = 0;

char deviceId[32] = {};
bool storageReady = false;
bool telemetryQueueReady = false;
PersistentQueue telemetryQueue;
InfluxUploader influxUploader;
WebInterface webInterface;
DeviceSettings deviceSettings;
OtaUpdater otaUpdater;
bool wifiReconnectRequested = false;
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
uint32_t lastSensorRetryMs = 0;
uint8_t i2cDeviceCount = 0;
uint8_t i2cScanErrors = 0;
int i2cSdaLevel = HIGH;
int i2cSclLevel = HIGH;
bool i2cBusValid = false;
bool i2cDistancePresent = false;
bool i2cAmbientPresent = false;
char i2cAddressSummary[192] = "non ancora scansionato";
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
bool sessionResumeAvailable = false;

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

enum class DistanceInvalidReason : uint8_t {
  None,
  Timeout,
  I2cError,
  DeviceStatus,
  OutOfRange,
};

struct DistanceMeasurement {
  uint16_t millimeters = 0;
  DistanceInvalidReason invalidReason = DistanceInvalidReason::None;

  bool valid() const {
    return invalidReason == DistanceInvalidReason::None;
  }
};

struct FilteredDistance {
  uint16_t values[Config::FILTER_SAMPLE_COUNT] = {};
  size_t validCount = 0;
  size_t attempts = 0;
  uint16_t minimum = 0;
  uint16_t median = 0;
  uint16_t maximum = 0;
  float mean = NAN;

  bool available() const {
    return validCount >= Config::MIN_VALID_SAMPLES;
  }
};

enum class AmbientStatus : uint8_t {
  Ok,
  SensorNotReady,
  CommandError,
  ReadError,
  CrcError,
};

struct AmbientReading {
  float temperatureC = NAN;
  float humidityPercent = NAN;
  AmbientStatus status = AmbientStatus::SensorNotReady;
};

enum class DoughStatus : uint8_t {
  Ok,
  SensorNotReady,
  ConversionPending,
  ReadError,
};

struct DoughReading {
  float temperatureC = NAN;
  DoughStatus status = DoughStatus::SensorNotReady;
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

StatusLedState currentStatusLedState() {
  // In frigo il Wi-Fi puo' sparire e il NAS puo' essere spento: non sono
  // errori. Rosso solo se la prova e' davvero in pericolo.
  const bool errorActive = !storageReady || !distanceSensorReady || safeMode;
  if (errorActive) {
    return {StatusLedPattern::FastBlink, 24, 0, 0};
  }
  if (sessionActive) {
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

void scanI2cBus() {
  i2cDeviceCount = 0;
  i2cScanErrors = 0;
  i2cBusValid = false;
  i2cDistancePresent = false;
  i2cAmbientPresent = false;
  i2cAddressSummary[0] = '\0';
  i2cSdaLevel = digitalRead(Config::SDA_PIN);
  i2cSclLevel = digitalRead(Config::SCL_PIN);

  // A low idle line indicates a short, missing pull-up or a peripheral holding
  // the bus. Avoid 126 pointless transactions in that condition.
  if (i2cSdaLevel == HIGH && i2cSclLevel == HIGH) {
    for (uint8_t address = 1; address < 127; ++address) {
      Wire.beginTransmission(address);
      const uint8_t result = Wire.endTransmission();
      if (result == 0) {
        ++i2cDeviceCount;
        if (address == Config::VL53L0X_I2C_ADDRESS) {
          i2cDistancePresent = true;
        }
        if (address == Config::SHT3X_DEFAULT_I2C_ADDRESS ||
            address == Config::SHT3X_ALTERNATE_I2C_ADDRESS) {
          i2cAmbientPresent = true;
        }
        const size_t used = strlen(i2cAddressSummary);
        if (used + 8 < sizeof(i2cAddressSummary)) {
          snprintf(i2cAddressSummary + used,
                   sizeof(i2cAddressSummary) - used, "%s0x%02X",
                   used == 0 ? "" : ", ", address);
        }
      } else if (result != 2) {
        ++i2cScanErrors;
      }
      if ((address & 0x0F) == 0) yield();
    }
  }
  i2cSdaLevel = digitalRead(Config::SDA_PIN);
  i2cSclLevel = digitalRead(Config::SCL_PIN);
  i2cBusValid = i2cSdaLevel == HIGH && i2cSclLevel == HIGH &&
                i2cScanErrors == 0 && i2cDeviceCount <= 16;
  if (!i2cBusValid) {
    i2cDeviceCount = 0;
    i2cDistancePresent = false;
    i2cAmbientPresent = false;
    snprintf(i2cAddressSummary, sizeof(i2cAddressSummary),
             "bus bloccato o risposta anomala");
  } else if (i2cAddressSummary[0] == '\0') {
    snprintf(i2cAddressSummary, sizeof(i2cAddressSummary), "nessuno");
  }

  Serial.print(F("{\"schema\":\"fermentlab.event.v1\",\"type\":\"i2c_scan\",\"device_id\":\""));
  Serial.print(deviceId);
  Serial.print(F("\",\"frequency_hz\":"));
  Serial.print(Config::I2C_FREQUENCY_HZ);
  Serial.print(F(",\"sda_gpio\":"));
  Serial.print(Config::SDA_PIN);
  Serial.print(F(",\"sda_level\":"));
  Serial.print(i2cSdaLevel);
  Serial.print(F(",\"scl_gpio\":"));
  Serial.print(Config::SCL_PIN);
  Serial.print(F(",\"scl_level\":"));
  Serial.print(i2cSclLevel);
  Serial.print(F(",\"device_count\":"));
  Serial.print(i2cDeviceCount);
  Serial.print(F(",\"bus_valid\":"));
  Serial.print(i2cBusValid ? F("true") : F("false"));
  Serial.print(F(",\"scan_errors\":"));
  Serial.print(i2cScanErrors);
  Serial.print(F(",\"addresses\":\""));
  Serial.print(i2cAddressSummary);
  Serial.println(F("\"}"));
}

bool i2cDevicePresent(uint8_t address) {
  if (!i2cBusValid) return false;
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

bool initializeDistanceSensor() {
  if (!i2cDevicePresent(Config::VL53L0X_I2C_ADDRESS)) {
    emitEvent("error", "VL53L0X_NOT_FOUND");
    return false;
  }

  distanceSensor.setTimeout(Config::SENSOR_TIMEOUT_MS);
  if (!distanceSensor.init(true) ||
      !distanceSensor.setSignalRateLimit(Config::SIGNAL_RATE_LIMIT_MCPS) ||
      !distanceSensor.setMeasurementTimingBudget(
          Config::TIMING_BUDGET_MS * 1000UL)) {
    emitEvent("error", "VL53L0X_INIT_FAILED");
    return false;
  }
  distanceSensor.startContinuous();
  emitEvent("status", "VL53L0X_READY");
  return true;
}

uint32_t measurementTimeoutMs() {
  const uint32_t derived =
      Config::TIMING_BUDGET_MS + Config::TIMEOUT_MARGIN_MS;
  return std::max(derived, static_cast<uint32_t>(Config::SENSOR_TIMEOUT_MS));
}

DistanceMeasurement readDistanceMeasurement() {
  DistanceMeasurement measurement;
  const uint32_t startedAt = millis();

  while (true) {
    const uint8_t interruptStatus =
        distanceSensor.readReg(VL53L0X::RESULT_INTERRUPT_STATUS);
    if (distanceSensor.last_status != 0) {
      measurement.invalidReason = DistanceInvalidReason::I2cError;
      return measurement;
    }
    if ((interruptStatus & 0x07) != 0) {
      break;
    }
    if (millis() - startedAt >= measurementTimeoutMs()) {
      measurement.invalidReason = DistanceInvalidReason::Timeout;
      return measurement;
    }
    delay(1);
  }

  const uint8_t rawRangeStatus =
      distanceSensor.readReg(VL53L0X::RESULT_RANGE_STATUS);
  if (distanceSensor.last_status != 0) {
    measurement.invalidReason = DistanceInvalidReason::I2cError;
    return measurement;
  }
  const uint8_t deviceStatus = (rawRangeStatus & 0x78) >> 3;

  measurement.millimeters =
      distanceSensor.readReg16Bit(VL53L0X::RESULT_RANGE_STATUS + 10);
  const bool rangeReadOk = distanceSensor.last_status == 0;
  distanceSensor.writeReg(VL53L0X::SYSTEM_INTERRUPT_CLEAR, 0x01);

  if (!rangeReadOk || distanceSensor.last_status != 0) {
    measurement.invalidReason = DistanceInvalidReason::I2cError;
  } else if (deviceStatus != Config::DEVICE_STATUS_RANGE_COMPLETE) {
    measurement.invalidReason = DistanceInvalidReason::DeviceStatus;
  } else if (measurement.millimeters < Config::MIN_SENSOR_RANGE_MM ||
             measurement.millimeters > Config::MAX_SENSOR_RANGE_MM ||
             measurement.millimeters >= 8190) {
    measurement.invalidReason = DistanceInvalidReason::OutOfRange;
  }
  return measurement;
}

void warmUpDistanceSensor() {
  if (!distanceSensorReady) {
    return;
  }
  for (size_t index = 0; index < Config::WARMUP_READINGS; ++index) {
    (void)readDistanceMeasurement();
    delay(Config::SAMPLE_DELAY_MS);
  }
}

FilteredDistance acquireFilteredDistance() {
  FilteredDistance result;
  if (!distanceSensorReady) {
    return result;
  }

  while (result.validCount < Config::FILTER_SAMPLE_COUNT &&
         result.attempts < Config::MAX_SAMPLE_ATTEMPTS) {
    const DistanceMeasurement measurement = readDistanceMeasurement();
    ++result.attempts;
    if (measurement.valid()) {
      result.values[result.validCount++] = measurement.millimeters;
    }
    if (result.validCount < Config::FILTER_SAMPLE_COUNT) {
      delay(Config::SAMPLE_DELAY_MS);
    }
  }
  if (!result.available()) {
    return result;
  }

  std::sort(result.values, result.values + result.validCount);
  result.minimum = result.values[0];
  result.median = result.values[result.validCount / 2];
  result.maximum = result.values[result.validCount - 1];
  uint32_t sum = 0;
  for (size_t index = 0; index < result.validCount; ++index) {
    sum += result.values[index];
  }
  result.mean =
      static_cast<float>(sum) / static_cast<float>(result.validCount);
  return result;
}

bool sendSht3xCommand(uint16_t command) {
  Wire.beginTransmission(ambientSensorAddress);
  Wire.write(static_cast<uint8_t>(command >> 8));
  Wire.write(static_cast<uint8_t>(command & 0xFF));
  return Wire.endTransmission() == 0;
}

bool initializeAmbientSensor() {
  constexpr uint8_t addresses[] = {
      Config::SHT3X_DEFAULT_I2C_ADDRESS,
      Config::SHT3X_ALTERNATE_I2C_ADDRESS,
  };
  for (const uint8_t address : addresses) {
    if (!i2cDevicePresent(address)) {
      continue;
    }
    ambientSensorAddress = address;
    if (!sendSht3xCommand(0x30A2)) {
      continue;
    }
    delay(2);
    emitEvent("status", "SHT3X_READY");
    return true;
  }
  emitEvent("error", "SHT3X_NOT_FOUND");
  return false;
}

uint8_t sht3xCrc(const uint8_t* data, size_t length) {
  uint8_t crc = 0xFF;
  for (size_t index = 0; index < length; ++index) {
    crc ^= data[index];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x80) != 0
                ? static_cast<uint8_t>((crc << 1) ^ 0x31)
                : static_cast<uint8_t>(crc << 1);
    }
  }
  return crc;
}

AmbientReading readAmbientMeasurement() {
  AmbientReading reading;
  if (!ambientSensorReady) {
    return reading;
  }
  if (!sendSht3xCommand(0x2400)) {
    reading.status = AmbientStatus::CommandError;
    return reading;
  }
  delay(Config::SHT3X_MEASUREMENT_DELAY_MS);

  constexpr uint8_t byteCount = 6;
  uint8_t data[byteCount] = {};
  const size_t received = Wire.requestFrom(
      ambientSensorAddress, byteCount, static_cast<uint8_t>(true));
  if (received != byteCount) {
    while (Wire.available() > 0) {
      (void)Wire.read();
    }
    reading.status = AmbientStatus::ReadError;
    return reading;
  }
  for (uint8_t index = 0; index < byteCount; ++index) {
    data[index] = static_cast<uint8_t>(Wire.read());
  }
  if (sht3xCrc(data, 2) != data[2] ||
      sht3xCrc(data + 3, 2) != data[5]) {
    reading.status = AmbientStatus::CrcError;
    return reading;
  }

  const uint16_t rawTemperature =
      static_cast<uint16_t>((data[0] << 8) | data[1]);
  const uint16_t rawHumidity =
      static_cast<uint16_t>((data[3] << 8) | data[4]);
  reading.temperatureC =
      -45.0f + 175.0f * static_cast<float>(rawTemperature) / 65535.0f;
  reading.humidityPercent =
      100.0f * static_cast<float>(rawHumidity) / 65535.0f;
  reading.status = AmbientStatus::Ok;
  return reading;
}

const char* ambientStatusText(AmbientStatus status) {
  switch (status) {
    case AmbientStatus::Ok:
      return "OK";
    case AmbientStatus::SensorNotReady:
      return "SHT3X_NOT_READY";
    case AmbientStatus::CommandError:
      return "SHT3X_COMMAND_ERROR";
    case AmbientStatus::ReadError:
      return "SHT3X_READ_ERROR";
    case AmbientStatus::CrcError:
      return "SHT3X_CRC_ERROR";
  }
  return "SHT3X_UNKNOWN_ERROR";
}

void startDoughConversion() {
  if (!doughSensorReady) {
    return;
  }
  doughSensor.requestTemperaturesByAddress(doughSensorAddress);
  doughConversionStartedMs = millis();
  doughConversionPending = true;
}

bool initializeDoughSensor() {
  doughSensor.begin();
  doughSensor.setWaitForConversion(false);
  if (doughSensor.getDeviceCount() == 0 ||
      !doughSensor.getAddress(doughSensorAddress, 0) ||
      !doughSensor.validAddress(doughSensorAddress) ||
      !doughSensor.validFamily(doughSensorAddress)) {
    doughSensorReady = false;
    doughConversionPending = false;
    lastDoughTemperatureC = NAN;
    emitEvent("error", "DS18B20_NOT_FOUND");
    return false;
  }

  doughSensor.setResolution(doughSensorAddress,
                            Config::DS18B20_RESOLUTION_BITS);
  doughSensorReady = true;
  lastDoughTemperatureC = NAN;
  startDoughConversion();
  emitEvent("status", "DS18B20_READY");
  return true;
}

void serviceDoughSensor() {
  if (!doughSensorReady) {
    return;
  }
  if (!doughConversionPending) {
    startDoughConversion();
    return;
  }
  if (millis() - doughConversionStartedMs < Config::DS18B20_CONVERSION_MS) {
    return;
  }

  const float temperatureC = doughSensor.getTempC(doughSensorAddress);
  doughConversionPending = false;
  if (temperatureC == DEVICE_DISCONNECTED_C || isnan(temperatureC) ||
      temperatureC < -55.0f || temperatureC > 125.0f) {
    doughSensorReady = false;
    lastDoughTemperatureC = NAN;
    emitEvent("error", "DS18B20_LOST");
    return;
  }
  lastDoughTemperatureC = temperatureC;
  startDoughConversion();
}

DoughReading currentDoughReading() {
  DoughReading reading;
  if (!doughSensorReady) {
    return reading;
  }
  if (isnan(lastDoughTemperatureC)) {
    reading.status = DoughStatus::ConversionPending;
    return reading;
  }
  reading.temperatureC = lastDoughTemperatureC;
  reading.status = DoughStatus::Ok;
  return reading;
}

const char* doughStatusText(DoughStatus status) {
  switch (status) {
    case DoughStatus::Ok:
      return "OK";
    case DoughStatus::SensorNotReady:
      return "DS18B20_NOT_READY";
    case DoughStatus::ConversionPending:
      return "DS18B20_CONVERSION_PENDING";
    case DoughStatus::ReadError:
      return "DS18B20_READ_ERROR";
  }
  return "DS18B20_UNKNOWN_ERROR";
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
    Serial.println(F("/settings\"}"));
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
    nextWifiAttemptMs = completedCycle ? now + wifiRetryDelayMs : now;
    if (completedCycle) {
      wifiRetryDelayMs = std::min(wifiRetryDelayMs * 2,
                                  Config::WIFI_RETRY_MAX_MS);
    }
    return;
  }

  if (static_cast<int32_t>(now - nextWifiAttemptMs) < 0) {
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

void serviceSensorRecovery() {
  const uint32_t now = millis();
  if (now - lastSensorRetryMs < Config::SENSOR_RETRY_INTERVAL_MS) {
    return;
  }
  lastSensorRetryMs = now;
  scanI2cBus();

  if (distanceSensorReady && !i2cDistancePresent) {
    distanceSensorReady = false;
    emitEvent("error", "VL53L0X_LOST");
  }
  if (ambientSensorReady && !i2cAmbientPresent) {
    ambientSensorReady = false;
    emitEvent("error", "SHT3X_LOST");
  }

  if (!distanceSensorReady && i2cBusValid) {
    distanceSensorReady = initializeDistanceSensor();
    if (distanceSensorReady) {
      warmUpDistanceSensor();
      emitEvent("status", "VL53L0X_RECOVERED");
    }
  }
  if (!ambientSensorReady && i2cBusValid) {
    ambientSensorReady = initializeAmbientSensor();
    if (ambientSensorReady) {
      emitEvent("status", "SHT3X_RECOVERED");
    }
  }
  if (!doughSensorReady && initializeDoughSensor()) {
    emitEvent("status", "DS18B20_RECOVERED");
  }
}

float calibratedExternalDistanceMm(float rawMedianMm) {
  if (!std::isfinite(rawMedianMm) ||
      Config::DISTANCE_CALIBRATION_COUNT < 2 ||
      rawMedianMm < Config::DISTANCE_CALIBRATION[0].rawMedianMm ||
      rawMedianMm > Config::DISTANCE_CALIBRATION[
                        Config::DISTANCE_CALIBRATION_COUNT - 1]
                        .rawMedianMm) {
    return NAN;
  }

  for (size_t index = 1; index < Config::DISTANCE_CALIBRATION_COUNT;
       ++index) {
    const auto& lower = Config::DISTANCE_CALIBRATION[index - 1];
    const auto& upper = Config::DISTANCE_CALIBRATION[index];
    if (rawMedianMm <= upper.rawMedianMm) {
      const float fraction =
          (rawMedianMm - lower.rawMedianMm) /
          (upper.rawMedianMm - lower.rawMedianMm);
      return lower.externalDistanceMm +
             fraction * (upper.externalDistanceMm -
                         lower.externalDistanceMm);
    }
  }
  return NAN;
}

// Distanza calibrata -> altezza dell'impasto; NAN se fuori dal campo valido.
float doughHeightFrom(const FilteredDistance& distance, float* distanceMm) {
  *distanceMm = NAN;
  if (!distance.available()) return NAN;
  const float corrected =
      calibratedExternalDistanceMm(static_cast<float>(distance.median));
  if (!std::isfinite(corrected) || corrected < Config::CALIBRATED_MIN_MM ||
      corrected > Config::CALIBRATED_MAX_MM) {
    return NAN;
  }
  *distanceMm = corrected;
  return Config::SENSOR_TO_CONTAINER_BOTTOM_MM - corrected;
}

// L'archivio su InfluxDB e' facoltativo. Se non e' configurato non si accoda
// nulla, e un NAS spento a lungo non puo' riempire la memoria della prova.
bool telemetryWanted() {
  return telemetryQueueReady && !safeMode &&
         deviceSettings.anyInfluxConfigured() &&
         LittleFS.totalBytes() - LittleFS.usedBytes() >
             Config::STORAGE_RESERVE_BYTES;
}

void emitMeasurement() {
  const DoughReading dough = currentDoughReading();
  const AmbientReading ambient = readAmbientMeasurement();
  const FilteredDistance distance = acquireFilteredDistance();
  float distanceMm = NAN;
  const float heightMm = doughHeightFrom(distance, &distanceMm);

  // Il tempo viene dall'orologio, non da millis(): resta giusto dopo un reset.
  const time_t now = time(nullptr);
  const uint32_t elapsedS =
      now > static_cast<time_t>(currentTest.startEpoch)
          ? static_cast<uint32_t>(now - currentTest.startEpoch)
          : 0;
  const uint32_t sequence = currentTest.sequence++;
  currentTest.tracker.add(elapsedS / 60, heightMm, dough.temperatureC,
                          ambient.temperatureC);
  if (!testStore.saveActive(currentTest)) {
    emitEvent("error", "TEST_SAVE_FAILED");
  }

  Serial.print(F("{\"schema\":\"fermentlab.measurement.v1\",\"type\":\"measurement\",\"session_id\":\""));
  Serial.print(currentTest.sessionId);
  Serial.print(F("\",\"sequence\":"));
  Serial.print(sequence);
  Serial.print(F(",\"elapsed_ms\":"));
  Serial.print(elapsedS * 1000UL);
  Serial.print(F(",\"ambient_temperature_c\":"));
  printJsonFloat(Serial, ambient.temperatureC);
  Serial.print(F(",\"dough_temperature_c\":"));
  printJsonFloat(Serial, dough.temperatureC);
  Serial.print(F(",\"dough_height_mm\":"));
  printJsonFloat(Serial, heightMm);
  Serial.println(F("}"));

  if (telemetryWanted()) {
    // La ricetta parte con la prima misura e non allo START, dove le scritture
    // su LittleFS facevano resettare la scheda.
    if (sequence == 0 &&
        !telemetryQueue.enqueue(
            recipeToInfluxLineProtocol(deviceId, currentTest))) {
      emitEvent("error", "RECIPE_QUEUE_WRITE_FAILED");
    }
    TelemetryRecord record;
    record.deviceId = deviceId;
    record.sessionId = currentTest.sessionId;
    record.sequence = sequence;
    record.timestamp = now;
    record.elapsedMs = elapsedS * 1000UL;
    record.doughTemperatureC = dough.temperatureC;
    record.ambientTemperatureC = ambient.temperatureC;
    record.humidityPercent = ambient.humidityPercent;
    record.distanceMm = distanceMm;
    record.doughHeightMm = heightMm;
    if (!telemetryQueue.enqueue(toInfluxLineProtocol(record))) {
      emitEvent("error", "TELEMETRY_QUEUE_WRITE_FAILED");
    }
  }
  lastMeasurementTimestamp = now;
}

const char* startBlocker() {
  if (safeMode) {
    return "La scheda si è riavviata troppe volte. Staccala dalla corrente e riattaccala.";
  }
  if (!storageReady) return "La memoria della scheda non risponde.";
  if (!distanceSensorReady) {
    return "Non trovo il sensore di altezza. Controlla il cavo.";
  }
  return nullptr;
}

void startSession() {
  if (sessionActive || startBlocker() != nullptr) return;
  const time_t now = time(nullptr);
  char iso[40] = {};
  char date[9] = {};
  char clock[7] = {};
  if (now < Config::MIN_VALID_EPOCH ||
      !formatLocalTime(now, iso, sizeof(iso), date, sizeof(date), clock,
                       sizeof(clock))) {
    emitEvent("error", "SESSION_REJECTED_TIME_UNAVAILABLE");
    return;
  }
  currentTest.begin(testStore.recipe(), static_cast<uint32_t>(now));
  snprintf(currentTest.sessionId, sizeof(currentTest.sessionId), "%s-%s-%s",
           date, clock, deviceId);
  sessionResumeAvailable = false;
  sessionActive = true;
  // Niente scritture su flash qui (vedi README, "Da non toccare"). La prima
  // misura arriva dopo pochi secondi, dal ciclo normale.
  lastReadingMs = millis() - Config::READING_INTERVAL_S * 1000UL +
                  Config::FIRST_READING_DELAY_MS;
  Serial.print(F("{\"schema\":\"fermentlab.session.v1\",\"type\":\"session_start\",\"session_id\":\""));
  Serial.print(currentTest.sessionId);
  Serial.println(F("\"}"));
}

void resumeSession() {
  sessionResumeAvailable = false;
  sessionActive = true;
  lastReadingMs = millis() - Config::READING_INTERVAL_S * 1000UL +
                  Config::FIRST_READING_DELAY_MS;
  emitEvent("status", "SESSION_RESUMED");
}

void stopSession() {
  if (!sessionActive) return;
  sessionActive = false;
  Serial.print(F("{\"schema\":\"fermentlab.session.v1\",\"type\":\"session_end\",\"session_id\":\""));
  Serial.print(currentTest.sessionId);
  Serial.println(F("\"}"));
  // La prova attiva si cancella solo dopo averla messa nell'archivio.
  if (!currentTest.tracker.hasBaseline() || testStore.archive(currentTest)) {
    testStore.clearActive();
  } else {
    emitEvent("error", "TEST_ARCHIVE_FAILED");
  }
}

String jsonFloatValue(float value, uint8_t decimals = 3) {
  return isnan(value) || isinf(value) ? String("null")
                                      : String(value,
                                               static_cast<unsigned int>(decimals));
}

void appendJsonString(String& output, const String& value) {
  output += '"';
  for (size_t index = 0; index < value.length(); ++index) {
    const char c = value[index];
    if (c == '"' || c == '\\') output += '\\';
    if (c == '\n' || c == '\r') {
      output += ' ';
    } else {
      output += c;
    }
  }
  output += '"';
}

void appendTimeOrNull(String& json, time_t timestamp) {
  char iso[40] = {};
  if (timestamp >= Config::MIN_VALID_EPOCH &&
      formatLocalTime(timestamp, iso, sizeof(iso))) {
    appendJsonString(json, String(iso));
  } else {
    json += F("null");
  }
}

void appendFirmwareJson(String& json) {
  json += F(",\"firmware_version\":");
  appendJsonString(json, String(FirmwareInfo::VERSION));
  json += F(",\"firmware_build\":");
  appendJsonString(json, String(FirmwareInfo::BUILD));
  json += F(",\"firmware_install_method\":");
  appendJsonString(json, otaUpdater.installMethod());
  json += F(",\"firmware_installed_at\":");
  appendTimeOrNull(json, otaUpdater.installedAt());
  json += F(",\"firmware_previous_version\":");
  if (otaUpdater.previousVersion().length() > 0) {
    appendJsonString(json, otaUpdater.previousVersion());
  } else {
    json += F("null");
  }
  json += F(",\"firmware_pending_verify\":");
  json += otaUpdater.pendingVerify() ? F("true") : F("false");
  json += F(",\"ota_auto\":");
  json += deviceSettings.otaAutomatic() && !otaUpdater.developmentBuild()
              ? F("true")
              : F("false");
  json += F(",\"ota_development_build\":");
  json += otaUpdater.developmentBuild() ? F("true") : F("false");
  json += F(",\"ota_check_pending\":");
  json += otaUpdater.manualPending() ? F("true") : F("false");
  json += F(",\"ota_last_check_at\":");
  appendTimeOrNull(json, otaUpdater.lastCheckAt());
  json += F(",\"ota_last_result\":");
  if (otaUpdater.lastResult().length() > 0) {
    appendJsonString(json, otaUpdater.lastResult());
  } else {
    json += F("null");
  }
  json += F(",\"ota_latest_version\":");
  if (otaUpdater.latestVersion().length() > 0) {
    appendJsonString(json, otaUpdater.latestVersion());
  } else {
    json += F("null");
  }
  json += F(",\"wifi_ssid\":");
  appendJsonString(json, WiFi.status() == WL_CONNECTED ? WiFi.SSID()
                                                       : String());
  json += F(",\"setup_ap_active\":");
  json += setupApActive ? F("true") : F("false");
  json += F(",\"setup_ap_ssid\":");
  appendJsonString(json, setupApActive ? String(setupApSsid) : String());
  json += F(",\"influx_configured\":");
  json += deviceSettings.anyInfluxConfigured() ? F("true") : F("false");
}

String webStatusJson() {
  const time_t timestamp = time(nullptr);
  char isoTimestamp[40] = {};
  const bool timeValid =
      timestamp >= Config::MIN_VALID_EPOCH &&
      formatLocalTime(timestamp, isoTimestamp, sizeof(isoTimestamp));

  char lastMeasurementIso[40] = {};
  const bool lastMeasurementAvailable =
      lastMeasurementTimestamp >= Config::MIN_VALID_EPOCH &&
      formatLocalTime(lastMeasurementTimestamp, lastMeasurementIso,
                      sizeof(lastMeasurementIso));
  String json;
  json.reserve(1400);
  json += F("{\"device_id\":\"");
  json += deviceId;
  json += F("\",\"board_profile\":\"");
  json += Config::BOARD_PROFILE;
  json += F("\",\"reset_reason\":\"");
  json += resetReasonText(bootResetReason);
  json += F("\",\"safe_mode\":");
  json += safeMode ? F("true") : F("false");
  json += F(",\"free_heap_bytes\":");
  json += String(ESP.getFreeHeap());
  json += F(",\"session_active\":");
  json += sessionActive ? F("true") : F("false");
  json += F(",\"session_id\":");
  if (sessionActive) {
    json += '"';
    json += currentTest.sessionId;
    json += '"';
  } else {
    json += F("null");
  }
  json += F(",\"timestamp\":");
  if (timeValid) {
    json += '"';
    json += isoTimestamp;
    json += '"';
  } else {
    json += F("null");
  }
  json += F(",\"time_valid\":");
  json += timeValid ? F("true") : F("false");
  json += F(",\"storage_ready\":");
  json += storageReady ? F("true") : F("false");
  json += F(",\"telemetry_queue_ready\":");
  json += telemetryQueueReady ? F("true") : F("false");
  json += F(",\"distance_sensor_ready\":");
  json += distanceSensorReady ? F("true") : F("false");
  json += F(",\"ambient_sensor_ready\":");
  json += ambientSensorReady ? F("true") : F("false");
  const DoughReading dough = currentDoughReading();
  json += F(",\"dough_sensor_ready\":");
  json += doughSensorReady ? F("true") : F("false");
  json += F(",\"dough_sensor_gpio\":");
  json += String(Config::DS18B20_PIN);
  json += F(",\"dough_temperature_c\":");
  json += jsonFloatValue(dough.temperatureC);
  json += F(",\"dough_status\":\"");
  json += doughStatusText(dough.status);
  json += '"';
  json += F(",\"i2c_frequency_hz\":");
  json += String(Config::I2C_FREQUENCY_HZ);
  json += F(",\"i2c_sda_level\":");
  json += String(i2cSdaLevel);
  json += F(",\"i2c_scl_level\":");
  json += String(i2cSclLevel);
  json += F(",\"i2c_device_count\":");
  json += String(i2cDeviceCount);
  json += F(",\"i2c_bus_valid\":");
  json += i2cBusValid ? F("true") : F("false");
  json += F(",\"i2c_scan_errors\":");
  json += String(i2cScanErrors);
  json += F(",\"i2c_addresses\":\"");
  json += i2cAddressSummary;
  json += '"';
  json += F(",\"ip\":\"");
  json += WiFi.localIP().toString();
  json += F("\",\"rssi_dbm\":");
  json += String(WiFi.RSSI());
  json += F(",\"uptime_s\":");
  json += String(millis() / 1000UL);
  json += F(",\"session_measurements\":");
  json += String(currentTest.sequence);
  json += F(",\"last_measurement_at\":");
  if (lastMeasurementAvailable) {
    json += '"';
    json += lastMeasurementIso;
    json += '"';
  } else {
    json += F("null");
  }
  json += F(",\"queue_records\":");
  json += String(telemetryQueueReady ? telemetryQueue.pendingRecords() : 0);
  appendFirmwareJson(json);
  json += '}';
  return json;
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
  if (sessionActive) {
    return F("{\"ok\":false,\"message\":\"C'è una prova in corso: l'aggiornamento si fa quando finisce.\"}");
  }
  return F("{\"ok\":true,\"message\":\"Controllo aggiornamenti avviato.\"}");
}

String webTestJson() {
  showOneShotReadingLed();
  const time_t timestamp = time(nullptr);
  char isoTimestamp[40] = {};
  const bool timeValid =
      timestamp >= Config::MIN_VALID_EPOCH &&
      formatLocalTime(timestamp, isoTimestamp, sizeof(isoTimestamp));
  const DoughReading dough = currentDoughReading();
  const AmbientReading ambient = readAmbientMeasurement();
  const FilteredDistance distance = acquireFilteredDistance();

  float correctedDistanceMm = NAN;
  const float doughHeightMm = doughHeightFrom(distance, &correctedDistanceMm);
  const char* distanceStatus =
      !distanceSensorReady          ? "VL53L0X_NOT_READY"
      : !distance.available()       ? "INSUFFICIENT_READINGS"
      : std::isnan(doughHeightMm)   ? "OUTSIDE_CALIBRATED_RANGE"
                                    : "OK";

  String json;
  json.reserve(416);
  json += F("{\"timestamp\":");
  if (timeValid) {
    json += '"';
    json += isoTimestamp;
    json += '"';
  } else {
    json += F("null");
  }
  json += F(",\"dough_temperature_c\":");
  json += jsonFloatValue(dough.temperatureC);
  json += F(",\"dough_status\":\"");
  json += doughStatusText(dough.status);
  json += '"';
  json += F(",\"ambient_temperature_c\":");
  json += jsonFloatValue(ambient.temperatureC);
  json += F(",\"humidity_pct\":");
  json += jsonFloatValue(ambient.humidityPercent);
  json += F(",\"ambient_status\":\"");
  json += ambientStatusText(ambient.status);
  json += F("\",\"distance_raw_median_mm\":");
  json += distance.available() ? String(distance.median) : String("null");
  json += F(",\"distance_corrected_mm\":");
  json += jsonFloatValue(correctedDistanceMm);
  json += F(",\"dough_height_mm\":");
  json += jsonFloatValue(doughHeightMm);
  json += F(",\"distance_status\":\"");
  json += distanceStatus;
  json += F("\"}");
  updateStatusLed();
  return json;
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
  out["id"] = test.startEpoch;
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

String testJson() {
  JsonDocument doc;
  doc["attiva"] = sessionActive;
  doc["versione"] = FirmwareInfo::VERSION;
  if (startBlocker() != nullptr) {
    doc["blocco"] = startBlocker();
  } else {
    doc["blocco"] = nullptr;
  }
  setNumber(doc.as<JsonObject>(), "impasto", currentDoughReading().temperatureC);
  if (sessionActive) {
    describeTest(doc["prova"].to<JsonObject>(), currentTest, true);
    const DoughTracker& tracker = currentTest.tracker;
    char text[160] = {};
    tracker.sentence(text, sizeof(text));
    doc["frase"] = text;
    doc["frigo"] = tracker.inFridge();
    if (tracker.hasBaseline()) {
      doc["crescita"] = static_cast<int>(std::lround(tracker.growthPct()));
    } else {
      doc["crescita"] = nullptr;
    }
  } else {
    testStore.recipe().toJson(doc["ricetta"].to<JsonObject>());
  }
  String out;
  serializeJson(doc, out);
  return out;
}

String pastTestsJson() {
  JsonDocument doc;
  JsonArray list = doc.to<JsonArray>();
  testStore.forEach([&](const DoughTest& test) {
    describeTest(list.add<JsonObject>(), test, false);
  });
  String out;
  serializeJson(doc, out);
  return out;
}

String pastTestJson(uint32_t id) {
  std::unique_ptr<DoughTest> test(new DoughTest);
  if (!testStore.load(id, *test)) return webReply(false, "Prova non trovata.");
  JsonDocument doc;
  describeTest(doc.to<JsonObject>(), *test, true);
  String out;
  serializeJson(doc, out);
  return out;
}

String deletePastTest(uint32_t id) {
  return testStore.remove(id) ? webReply(true, "Prova eliminata.")
                              : webReply(false, "Prova non trovata.");
}

String saveRecipeFromWeb(const String& body) {
  if (sessionActive) return webReply(false, "C'è già una prova in corso.");
  JsonDocument doc;
  Recipe recipe;
  if (deserializeJson(doc, body) != DeserializationError::Ok ||
      !recipe.fromJson(doc.as<JsonObjectConst>())) {
    return webReply(false, "Ricontrolla i numeri della ricetta.");
  }
  return testStore.saveRecipe(recipe)
             ? webReply(true, "Ricetta salvata.")
             : webReply(false, "Non riesco a salvare la ricetta.");
}

// phoneEpoch: l'ora del telefono, usata solo se la scheda non ha Internet.
String startFromWeb(uint32_t phoneEpoch) {
  if (sessionActive) return webReply(false, "C'è già una prova in corso.");
  if (startBlocker() != nullptr) return webReply(false, startBlocker());
  if (time(nullptr) < Config::MIN_VALID_EPOCH) {
    if (static_cast<time_t>(phoneEpoch) < Config::MIN_VALID_EPOCH) {
      return webReply(false, "La scheda non sa che ore sono.");
    }
    const timeval now = {static_cast<time_t>(phoneEpoch), 0};
    settimeofday(&now, nullptr);
  }
  startRequested = true;
  webRequestAtMs = millis();
  return webReply(true, "Prova avviata.");
}

String stopFromWeb() {
  if (!sessionActive) return webReply(false, "Nessuna prova in corso.");
  stopRequested = true;
  webRequestAtMs = millis();
  return webReply(true, "Prova finita.");
}

String forceInfluxFlushFromWeb() {
  if (!telemetryQueueReady) {
    return F("{\"ok\":false,\"message\":\"Coda persistente non pronta.\"}");
  }
  influxUploader.forceNextAttempt();
  String json = F("{\"ok\":true,\"message\":\"Upload forzato. La coda verrà processata appena possibile.\",\"queue_records\":");
  json += String(telemetryQueue.pendingRecords());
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
    if (telemetryQueueReady) {
      influxUploader.begin(telemetryQueue, deviceSettings);
    }
    emitEvent(telemetryQueueReady ? "status" : "error",
              telemetryQueueReady ? "TELEMETRY_QUEUE_READY"
                                  : "TELEMETRY_QUEUE_FAILED");
    sessionResumeAvailable = !safeMode && testStore.loadActive(currentTest);
  }
  setenv("TZ", Config::TIMEZONE, 1);
  tzset();

  Wire.begin(Config::SDA_PIN, Config::SCL_PIN);
  Wire.setClock(Config::I2C_FREQUENCY_HZ);
  Wire.setTimeOut(Config::I2C_TRANSACTION_TIMEOUT_MS);
  delay(100);
  scanI2cBus();

  distanceSensorReady = initializeDistanceSensor();
  warmUpDistanceSensor();
  ambientSensorReady = initializeAmbientSensor();
  doughSensorReady = initializeDoughSensor();
  lastSensorRetryMs = millis();

  WebHandlers handlers;
  handlers.test = testJson;
  handlers.pastTests = pastTestsJson;
  handlers.pastTest = pastTestJson;
  handlers.deletePastTest = deletePastTest;
  handlers.saveRecipe = saveRecipeFromWeb;
  handlers.start = startFromWeb;
  handlers.stop = stopFromWeb;
  handlers.status = webStatusJson;
  handlers.probe = webTestJson;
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
  Serial.print(F("\",\"sda_gpio\":"));
  Serial.print(Config::SDA_PIN);
  Serial.print(F(",\"scl_gpio\":"));
  Serial.print(Config::SCL_PIN);
  Serial.print(F(",\"ds18b20_gpio\":"));
  Serial.print(Config::DS18B20_PIN);
  Serial.print(F(",\"interval_s\":"));
  Serial.print(Config::READING_INTERVAL_S);
  Serial.println(F("}"));
}

void loop() {
  serviceConnectivity();
  serviceSensorRecovery();
  serviceDoughSensor();
  webInterface.tick();

  if ((startRequested || stopRequested) && millis() - webRequestAtMs >= 120UL) {
    if (stopRequested) stopSession();
    if (startRequested) startSession();
    startRequested = false;
    stopRequested = false;
  }

  if (!sessionActive && sessionResumeAvailable &&
      time(nullptr) >= Config::MIN_VALID_EPOCH) {
    resumeSession();
  }

  if (sessionActive &&
      millis() - lastReadingMs >= Config::READING_INTERVAL_S * 1000UL) {
    emitMeasurement();
    lastReadingMs = millis();
  }

  // Dieci minuti senza crash: i precedenti non contano piu'.
  if (crashCount > 0 && !safeMode && millis() > 600000UL) crashCount = 0;

  if (telemetryQueueReady) {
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
    const bool idle = !sessionActive && !sessionResumeAvailable &&
                      !startRequested && !safeMode;
    otaUpdater.service(networkReady, idle, deviceSettings.otaAutomatic());
  }
  updateStatusLed();
  delay(2);
}
