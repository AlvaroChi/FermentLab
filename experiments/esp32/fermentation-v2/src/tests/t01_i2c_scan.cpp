// T01 — I2C address scan (read-only probe, writes no registers).

#include <Arduino.h>
#include <Wire.h>

namespace {
#ifndef FERMENTLAB_I2C_SDA
#define FERMENTLAB_I2C_SDA 8
#endif
#ifndef FERMENTLAB_I2C_SCL
#define FERMENTLAB_I2C_SCL 9
#endif
constexpr int I2C_SDA_PIN = FERMENTLAB_I2C_SDA;
constexpr int I2C_SCL_PIN = FERMENTLAB_I2C_SCL;
constexpr uint32_t I2C_FREQUENCY_HZ = 100000;
constexpr uint32_t SCAN_INTERVAL_MS = 3000;

const char* knownDevice(uint8_t address) {
  switch (address) {
    case 0x29: return "VL53L4CD ToF";
    case 0x44: return "SHT31 (ADDR low)";
    case 0x45: return "SHT31 (ADDR high)";
    case 0x68: return "DS3231 RTC";
    case 0x70: return "TCA9548A (A0-A2 low)";
    default:
      if (address >= 0x50 && address <= 0x57) {
        return "AT24C32 EEPROM";
      }
      return "unknown";
  }
}

void scanI2c() {
  uint8_t count = 0;
  Serial.println("\nI2C scan");
  for (uint8_t address = 1; address < 127; ++address) {
    Wire.beginTransmission(address);
    const uint8_t error = Wire.endTransmission();
    if (error == 0) {
      Serial.printf("  0x%02X  %s\n", address, knownDevice(address));
      ++count;
    } else if (error == 4) {
      Serial.printf("  0x%02X  bus error\n", address);
    }
  }
  Serial.printf("Found: %u device(s)\n", count);
}
}  // namespace

void setup() {
  Serial.begin(115200);
  const uint32_t start = millis();
  while (!Serial && millis() - start < 5000) delay(10);
  delay(500);
  Serial.println("FermentLab V2 hardware test: I2C scanner");
  Serial.printf("SDA=GPIO%d SCL=GPIO%d frequency=%lu Hz\n",
                I2C_SDA_PIN, I2C_SCL_PIN,
                static_cast<unsigned long>(I2C_FREQUENCY_HZ));
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQUENCY_HZ);
}

void loop() {
  scanI2c();
  delay(SCAN_INTERVAL_MS);
}
