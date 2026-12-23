#include "Rtc.h"

#include <Arduino.h>
#include <Wire.h>

#include "Config.h"

namespace {

constexpr uint8_t ADDRESS = 0x68;
constexpr uint8_t STATUS_REGISTER = 0x0F;
constexpr uint8_t OSCILLATOR_STOPPED = 0x80;

int fromBcd(uint8_t value) { return (value >> 4) * 10 + (value & 0x0F); }
uint8_t toBcd(int value) { return static_cast<uint8_t>((value / 10 * 16) + value % 10); }

bool readRegisters(uint8_t first, uint8_t* data, uint8_t size) {
  Wire.beginTransmission(ADDRESS);
  Wire.write(first);
  if (Wire.endTransmission() != 0) return false;
  if (Wire.requestFrom(ADDRESS, size) != size) return false;
  for (uint8_t i = 0; i < size; ++i) data[i] = Wire.read();
  return true;
}

// Giorni dal 1970 di una data del calendario gregoriano.
long daysFromCivil(int year, int month, int day) {
  year -= month <= 2;
  const long era = year / 400;
  const int yoe = year - static_cast<int>(era) * 400;
  const int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  return era * 146097L + yoe * 365L + yoe / 4 - yoe / 100 + doy - 719468L;
}

}  // namespace

bool rtcRead(time_t& out) {
  uint8_t status = 0;
  uint8_t t[7] = {};
  if (!readRegisters(STATUS_REGISTER, &status, 1) ||
      (status & OSCILLATOR_STOPPED) != 0 || !readRegisters(0, t, sizeof(t))) {
    return false;
  }
  if ((t[2] & 0x40) != 0) return false;  // 12 ore: non l'abbiamo scritta noi
  const long days = daysFromCivil(2000 + fromBcd(t[6]), fromBcd(t[5] & 0x1F),
                                  fromBcd(t[4] & 0x3F));
  out = static_cast<time_t>(days) * 86400 + fromBcd(t[2] & 0x3F) * 3600 +
        fromBcd(t[1] & 0x7F) * 60 + fromBcd(t[0] & 0x7F);
  return out >= Config::MIN_VALID_EPOCH;
}

bool rtcWrite(time_t now) {
  struct tm utc = {};
  gmtime_r(&now, &utc);
  Wire.beginTransmission(ADDRESS);
  Wire.write(static_cast<uint8_t>(0));
  Wire.write(toBcd(utc.tm_sec));
  Wire.write(toBcd(utc.tm_min));
  Wire.write(toBcd(utc.tm_hour));
  Wire.write(static_cast<uint8_t>(utc.tm_wday + 1));
  Wire.write(toBcd(utc.tm_mday));
  Wire.write(toBcd(utc.tm_mon + 1));
  Wire.write(toBcd(utc.tm_year - 100));
  if (Wire.endTransmission() != 0) return false;
  uint8_t status = 0;
  if (!readRegisters(STATUS_REGISTER, &status, 1)) return false;
  Wire.beginTransmission(ADDRESS);
  Wire.write(STATUS_REGISTER);
  Wire.write(static_cast<uint8_t>(status & ~OSCILLATOR_STOPPED));
  return Wire.endTransmission() == 0;
}
