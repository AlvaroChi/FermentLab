#include <Arduino.h>
#include <Wire.h>

namespace {

constexpr int I2C_SDA_PIN = 8;
constexpr int I2C_SCL_PIN = 9;
constexpr uint32_t I2C_FREQUENCY_HZ = 100000;
constexpr uint8_t TCA_ADDRESS = 0x70;
constexpr uint32_t SERIAL_WAIT_TIMEOUT_MS = 15000;

bool writeControl(uint8_t value) {
  Wire.beginTransmission(TCA_ADDRESS);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool readControl(uint8_t& value) {
  if (Wire.requestFrom(TCA_ADDRESS, static_cast<uint8_t>(1)) != 1) {
    return false;
  }
  value = Wire.read();
  return true;
}

void runTest() {
  uint8_t failures = 0;
  Serial.println("TCA9548A channel-selection test");

  for (uint8_t channel = 0; channel < 8; ++channel) {
    const uint8_t expected = static_cast<uint8_t>(1U << channel);
    uint8_t actual = 0;
    const bool writeOk = writeControl(expected);
    const bool readOk = writeOk && readControl(actual);
    const bool passed = readOk && actual == expected;
    Serial.printf("channel %u: write=0x%02X read=", channel, expected);
    if (readOk) {
      Serial.printf("0x%02X %s\n", actual, passed ? "PASS" : "FAIL");
    } else {
      Serial.println("ERROR FAIL");
    }
    if (!passed) {
      ++failures;
    }
  }

  uint8_t finalValue = 0xFF;
  const bool deselectPassed = writeControl(0) && readControl(finalValue) &&
                              finalValue == 0;
  Serial.printf("all channels off: read=0x%02X %s\n", finalValue,
                deselectPassed ? "PASS" : "FAIL");
  if (!deselectPassed) {
    ++failures;
  }

  Serial.printf("TCA9548A test: %s (%u failure(s))\n",
                failures == 0 ? "PASS" : "FAIL", failures);
}

}  // namespace

void setup() {
  Serial.begin(115200);
  const uint32_t waitStartedMs = millis();
  while (!Serial && millis() - waitStartedMs < SERIAL_WAIT_TIMEOUT_MS) {
    delay(10);
  }
  delay(250);
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN, I2C_FREQUENCY_HZ);
  Serial.printf("FermentLab V2 hardware test: TCA9548A at 0x%02X\n",
                TCA_ADDRESS);
  runTest();
  Serial.println("Send 't' to run the TCA test again");
}

void loop() {
  if (Serial.available() > 0) {
    const char command = static_cast<char>(Serial.read());
    while (Serial.available() > 0) {
      Serial.read();
    }
    if (command == 't' || command == 'T') {
      runTest();
      Serial.println("Send 't' to run the TCA test again");
    }
  }
  delay(10);
}
