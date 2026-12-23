#include "GlassSensors.h"

#include <Preferences.h>
#include <Wire.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr char NVS_NAMESPACE[] = "fl-vasi";
constexpr char NVS_KEY[] = "cfg";
constexpr uint8_t TOF_ADDRESS = 0x29;
constexpr uint8_t SHT_ADDRESSES[] = {0x44, 0x45};
constexpr uint8_t NO_ROM[8] = {};

// Solo VL53L0X: curva misurata il 4 agosto 2026 sul primo prototipo.
float correctVl53l0x(float raw) {
  const auto* table = Config::DISTANCE_CALIBRATION;
  const size_t n = Config::DISTANCE_CALIBRATION_COUNT;
  if (raw < table[0].rawMedianMm || raw > table[n - 1].rawMedianMm) return NAN;
  for (size_t i = 1; i < n; ++i) {
    if (raw > table[i].rawMedianMm) continue;
    const auto& a = table[i - 1];
    const auto& b = table[i];
    return a.externalDistanceMm +
           (raw - a.rawMedianMm) / (b.rawMedianMm - a.rawMedianMm) *
               (b.externalDistanceMm - a.externalDistanceMm);
  }
  return NAN;
}

uint8_t shtCrc(const uint8_t* data) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < 2; ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = crc & 0x80 ? static_cast<uint8_t>((crc << 1) ^ 0x31)
                       : static_cast<uint8_t>(crc << 1);
    }
  }
  return crc;
}

bool shtCommand(uint8_t address, uint16_t command) {
  Wire.beginTransmission(address);
  Wire.write(static_cast<uint8_t>(command >> 8));
  Wire.write(static_cast<uint8_t>(command & 0xFF));
  return Wire.endTransmission() == 0;
}

}  // namespace

void GlassSensors::begin() {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, true)) {
    Saved stored;
    if (prefs.getBytes(NVS_KEY, &stored, sizeof(stored)) == sizeof(stored)) {
      saved_ = stored;
    }
    prefs.end();
  }
  muxSeen_ = muxSeen_ || saved_.muxSeen;
  dallas_.setOneWire(&oneWire_);
  findBus();
  for (size_t g = 0; g < count(); ++g) findGlassSensors(g);
  findProbes();
  lastSearchMs_ = millis();
}

bool GlassSensors::save() {
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, false)) return false;
  const bool ok =
      prefs.putBytes(NVS_KEY, &saved_, sizeof(saved_)) == sizeof(saved_);
  prefs.end();
  return ok;
}

bool GlassSensors::answers(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

// Prova i cablaggi conosciuti e tiene quello dove risponde qualcuno.
void GlassSensors::findBus() {
  muxAddress_ = 0;
  sda_ = scl_ = -1;
  for (const auto& pins : Config::I2C_PINS) {
    Wire.end();
    Wire.begin(pins.sda, pins.scl, Config::I2C_FREQUENCY_HZ);
    Wire.setTimeOut(Config::I2C_TRANSACTION_TIMEOUT_MS);
    delay(20);
    for (uint8_t address = 0x70; address <= 0x77 && muxAddress_ == 0; ++address) {
      if (answers(address)) muxAddress_ = address;
    }
    if (muxAddress_ != 0 || answers(TOF_ADDRESS) || answers(SHT_ADDRESSES[0]) ||
        answers(SHT_ADDRESSES[1])) {
      sda_ = pins.sda;
      scl_ = pins.scl;
      break;
    }
  }
  if (muxAddress_ != 0) {
    muxSeen_ = true;
    if (!saved_.muxSeen) {
      saved_.muxSeen = true;
      save();
    }
  }
}

bool GlassSensors::selectGlass(size_t glass) {
  if (sda_ < 0) return false;
  if (!muxSeen_) return glass == 0;
  if (muxAddress_ == 0) return false;
  Wire.beginTransmission(muxAddress_);
  Wire.write(static_cast<uint8_t>(1U << glass));
  return Wire.endTransmission() == 0;
}

void GlassSensors::releaseBus() {
  if (muxAddress_ == 0) return;
  Wire.beginTransmission(muxAddress_);
  Wire.write(static_cast<uint8_t>(0));
  Wire.endTransmission();
}

void GlassSensors::findGlassSensors(size_t index) {
  Glass& glass = glasses_[index];
  if (!selectGlass(index)) {
    glass.height = HeightSensor::Missing;
    glass.shtAddress = 0;
    return;
  }
  if (glass.height == HeightSensor::Missing && answers(TOF_ADDRESS)) {
    glass.l0x.setBus(&Wire);
    glass.l0x.setTimeout(Config::SENSOR_TIMEOUT_MS);
    glass.l4cd.setBus(&Wire);
    glass.l4cd.setTimeout(Config::SENSOR_TIMEOUT_MS);
    if (glass.l0x.readReg(VL53L0X::IDENTIFICATION_MODEL_ID) == 0xEE) {
      if (glass.l0x.init(true) &&
          glass.l0x.setSignalRateLimit(Config::SIGNAL_RATE_LIMIT_MCPS) &&
          glass.l0x.setMeasurementTimingBudget(Config::TIMING_BUDGET_MS * 1000UL)) {
        glass.height = HeightSensor::VL53L0X_;
      }
    } else if (glass.l4cd.init() &&
               glass.l4cd.setRangeTiming(Config::TIMING_BUDGET_MS, 0)) {
      glass.height = HeightSensor::VL53L4CD_;
    }
  }
  if (glass.shtAddress == 0) {
    for (const uint8_t address : SHT_ADDRESSES) {
      if (answers(address)) {
        glass.shtAddress = address;
        break;
      }
    }
  }
  releaseBus();
}

// Mediana di sette letture buone; NAN se non ne arrivano abbastanza.
float GlassSensors::readDistance(Glass& glass) {
  const bool old = glass.height == HeightSensor::VL53L0X_;
  uint16_t values[Config::FILTER_SAMPLE_COUNT];
  size_t valid = 0;
  bool lost = false;

  old ? glass.l0x.startContinuous() : glass.l4cd.startContinuous();
  for (size_t attempt = 0;
       attempt < Config::MAX_SAMPLE_ATTEMPTS && valid < Config::FILTER_SAMPLE_COUNT;
       ++attempt) {
    uint16_t mm = 0;
    bool good = false;
    if (old) {
      mm = glass.l0x.readRangeContinuousMillimeters();
      const uint8_t status = glass.l0x.readReg(VL53L0X::RESULT_RANGE_STATUS);
      lost = glass.l0x.timeoutOccurred() || glass.l0x.last_status != 0;
      good = ((status & 0x78) >> 3) == Config::DEVICE_STATUS_RANGE_COMPLETE &&
             mm < 8190;
    } else {
      mm = glass.l4cd.read();
      lost = glass.l4cd.timeoutOccurred() || glass.l4cd.last_status != 0;
      good = glass.l4cd.ranging_data.range_status == 0;
    }
    if (lost) break;  // staccato: inutile aspettare altri timeout
    if (attempt >= Config::WARMUP_READINGS && good &&
        mm >= Config::MIN_SENSOR_RANGE_MM) {
      values[valid++] = mm;
    }
  }
  if (lost) {
    glass.height = HeightSensor::Missing;  // service() lo cerchera' di nuovo
    return NAN;
  }
  old ? glass.l0x.stopContinuous() : glass.l4cd.stopContinuous();
  if (valid < Config::MIN_VALID_SAMPLES) return NAN;
  std::sort(values, values + valid);
  const float median = values[valid / 2];
  return old ? correctVl53l0x(median) : median;
}

void GlassSensors::readAmbient(Glass& glass, GlassReading& reading) {
  if (!shtCommand(glass.shtAddress, 0x2400)) {
    glass.shtAddress = 0;
    return;
  }
  delay(Config::SHT3X_MEASUREMENT_DELAY_MS);
  uint8_t data[6] = {};
  const size_t received = Wire.requestFrom(
      glass.shtAddress, static_cast<uint8_t>(sizeof(data)));
  for (size_t i = 0; i < received && i < sizeof(data); ++i) data[i] = Wire.read();
  if (received != sizeof(data) || shtCrc(data) != data[2] ||
      shtCrc(data + 3) != data[5]) {
    return;
  }
  reading.ambientC = -45.0f + 175.0f * ((data[0] << 8) | data[1]) / 65535.0f;
  reading.humidityPct = 100.0f * ((data[3] << 8) | data[4]) / 65535.0f;
}

GlassReading GlassSensors::read(size_t index) {
  GlassReading reading;
  Glass& glass = glasses_[index];
  reading.doughC = glass.doughC;
  if (!selectGlass(index)) {
    glass.height = HeightSensor::Missing;
    glass.shtAddress = 0;
    return reading;
  }
  if (glass.height != HeightSensor::Missing) {
    reading.distanceMm = readDistance(glass);
    const float empty = tared(index) ? saved_.emptyMm[index]
                                     : Config::SENSOR_TO_CONTAINER_BOTTOM_MM;
    const float height = empty - reading.distanceMm;
    if (height > 0) reading.heightMm = height;  // falso anche con NAN
  }
  if (glass.shtAddress != 0) readAmbient(glass, reading);
  releaseBus();
  return reading;
}

bool GlassSensors::tared(size_t glass) const { return saved_.emptyMm[glass] > 0; }

bool GlassSensors::tare(size_t index) {
  Glass& glass = glasses_[index];
  if (glass.height == HeightSensor::Missing || !selectGlass(index)) return false;
  const float distance = readDistance(glass);
  releaseBus();
  // Un vaso da 15 cm: sotto i 6 o sopra i 25 non stiamo guardando il fondo.
  if (!(distance >= 60 && distance <= 250)) return false;
  saved_.emptyMm[index] = distance;
  return save();
}

void GlassSensors::findProbes() {
  converting_ = false;
  probeCount_ = 0;
  const auto search = [this](int pin) {
    oneWire_.begin(pin);
    if (!oneWire_.reset()) return false;
    oneWire_.reset_search();
    uint8_t rom[8];
    while (probeCount_ < Config::MAX_PROBES && oneWire_.search(rom)) {
      if (OneWire::crc8(rom, 7) == rom[7] && rom[0] == 0x28) {
        memcpy(probeRom_[probeCount_], rom, sizeof(rom));
        probeC_[probeCount_++] = NAN;
      }
    }
    return probeCount_ > 0;
  };
  if (probePin_ < 0 || !search(probePin_)) {
    probePin_ = -1;
    for (const int pin : Config::PROBE_PINS) {
      // Mai sui fili dell'I2C, ne' su quelli della microSD nel cablaggio da banco.
      if (pin == sda_ || pin == scl_ || (sda_ == 8 && pin >= 4 && pin <= 7)) continue;
      if (search(pin)) {
        probePin_ = pin;
        break;
      }
      pinMode(pin, INPUT);
    }
  }
  if (probeCount_ == 0) return;
  dallas_.setWaitForConversion(false);
  for (size_t p = 0; p < probeCount_; ++p) {
    dallas_.setResolution(probeRom_[p], Config::DS18B20_RESOLUTION_BITS);
  }
}

int GlassSensors::probeOf(size_t glass) const {
  const auto indexOf = [this](const uint8_t* rom) {
    for (size_t p = 0; p < probeCount_; ++p) {
      if (memcmp(probeRom_[p], rom, 8) == 0) return static_cast<int>(p);
    }
    return -1;
  };
  if (saved_.probesConfirmed) return indexOf(saved_.probe[glass]);
  return glass < probeCount_ ? static_cast<int>(glass) : -1;
}

bool GlassSensors::assignProbe(size_t glass, size_t probe) {
  if (glass >= count() || probe >= probeCount_) return false;
  keepProbeAssignment();
  // Se la sonda era di un altro vaso, i due se le scambiano.
  for (size_t g = 0; g < Config::MAX_GLASSES; ++g) {
    if (g != glass && memcmp(saved_.probe[g], probeRom_[probe], 8) == 0) {
      memcpy(saved_.probe[g], saved_.probe[glass], 8);
    }
  }
  memcpy(saved_.probe[glass], probeRom_[probe], 8);
  for (size_t g = 0; g < Config::MAX_GLASSES; ++g) glasses_[g].doughC = NAN;
  return save();
}

void GlassSensors::keepProbeAssignment() {
  if (saved_.probesConfirmed || probeCount_ == 0) return;
  for (size_t g = 0; g < Config::MAX_GLASSES; ++g) {
    memcpy(saved_.probe[g], g < probeCount_ ? probeRom_[g] : NO_ROM, 8);
  }
  saved_.probesConfirmed = true;
  save();
}

void GlassSensors::serviceProbes() {
  if (probeCount_ == 0) return;
  if (!converting_) {
    dallas_.requestTemperatures();
    converting_ = true;
    convertingSinceMs_ = millis();
    return;
  }
  if (millis() - convertingSinceMs_ < Config::PROBE_PERIOD_MS) return;
  converting_ = false;
  for (size_t p = 0; p < probeCount_; ++p) {
    const float c = dallas_.getTempC(probeRom_[p]);
    // 85 esatti e' il valore di accensione, non una misura.
    probeC_[p] = c > -55 && c < 125 && c != 85.0f ? c : NAN;
  }
  for (size_t g = 0; g < Config::MAX_GLASSES; ++g) {
    const int p = probeOf(g);
    glasses_[g].doughC = p < 0 ? NAN : probeC_[p];
  }
}

void GlassSensors::service() {
  serviceProbes();
  if (millis() - lastSearchMs_ < Config::SENSOR_RETRY_INTERVAL_MS) return;
  lastSearchMs_ = millis();
  if (sda_ < 0 || (muxSeen_ && (muxAddress_ == 0 || !answers(muxAddress_)))) {
    findBus();
  }
  bool probeMissing = false;
  for (size_t g = 0; g < count(); ++g) {
    if (glasses_[g].height == HeightSensor::Missing || glasses_[g].shtAddress == 0) {
      findGlassSensors(g);
    }
    if (std::isnan(glasses_[g].doughC)) probeMissing = true;
  }
  if (probeMissing) findProbes();
}
