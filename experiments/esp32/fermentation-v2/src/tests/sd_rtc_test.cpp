#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <Wire.h>

namespace {

constexpr int I2C_SDA_PIN = 8;
constexpr int I2C_SCL_PIN = 9;
constexpr uint32_t I2C_FREQUENCY_HZ = 100000;
constexpr uint8_t DS3231_ADDRESS = 0x68;
constexpr uint8_t AT24C32_ADDRESS = 0x57;

constexpr int SD_SCK_PIN = 4;
constexpr int SD_MISO_PIN = 5;
constexpr int SD_MOSI_PIN = 6;
constexpr int SD_CS_PIN = 7;
constexpr uint32_t SD_FREQUENCY_HZ = 10000000;
constexpr char TEST_FILE[] = "/FERMENTLAB_HW_TEST.TXT";
constexpr char TEST_CONTENT[] = "FermentLab SD+RTC hardware test";
constexpr uint32_t SERIAL_WAIT_TIMEOUT_MS = 15000;

uint8_t fromBcd(uint8_t value) {
  return static_cast<uint8_t>((value >> 4) * 10 + (value & 0x0F));
}

bool probeI2c(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

bool readRtcRegisters(uint8_t firstRegister, uint8_t* data, size_t length) {
  Wire.beginTransmission(DS3231_ADDRESS);
  Wire.write(firstRegister);
  if (Wire.endTransmission(false) != 0) {
    return false;
  }
  if (Wire.requestFrom(DS3231_ADDRESS, static_cast<uint8_t>(length)) != length) {
    return false;
  }
  for (size_t index = 0; index < length; ++index) {
    data[index] = Wire.read();
  }
  return true;
}

bool testRtc() {
  const bool eepromPresent = probeI2c(AT24C32_ADDRESS);
  const bool rtcPresent = probeI2c(DS3231_ADDRESS);
  Serial.printf("AT24C32 0x%02X: %s\n", AT24C32_ADDRESS,
                eepromPresent ? "PASS" : "FAIL");
  Serial.printf("DS3231  0x%02X: %s\n", DS3231_ADDRESS,
                rtcPresent ? "PASS" : "FAIL");
  if (!rtcPresent) {
    return false;
  }

  uint8_t timeRegisters[7] = {};
  uint8_t status = 0;
  if (!readRtcRegisters(0x00, timeRegisters, sizeof(timeRegisters)) ||
      !readRtcRegisters(0x0F, &status, 1)) {
    Serial.println("DS3231 register read: FAIL");
    return false;
  }

  const uint8_t seconds = fromBcd(timeRegisters[0] & 0x7F);
  const uint8_t minutes = fromBcd(timeRegisters[1] & 0x7F);
  uint8_t hours = 0;
  if ((timeRegisters[2] & 0x40) != 0) {
    hours = fromBcd(timeRegisters[2] & 0x1F);
    if ((timeRegisters[2] & 0x20) != 0 && hours != 12) {
      hours = static_cast<uint8_t>(hours + 12);
    } else if ((timeRegisters[2] & 0x20) == 0 && hours == 12) {
      hours = 0;
    }
  } else {
    hours = fromBcd(timeRegisters[2] & 0x3F);
  }
  const uint8_t day = fromBcd(timeRegisters[4] & 0x3F);
  const uint8_t month = fromBcd(timeRegisters[5] & 0x1F);
  const uint16_t year = static_cast<uint16_t>(2000 + fromBcd(timeRegisters[6]));

  Serial.printf("DS3231 register read: PASS, %04u-%02u-%02u %02u:%02u:%02u\n",
                year, month, day, hours, minutes, seconds);
  if ((status & 0x80) != 0) {
    Serial.println("DS3231 time warning: oscillator-stop flag is set");
  } else {
    Serial.println("DS3231 oscillator status: PASS");
  }
  return eepromPresent;
}

const char* cardTypeName(uint8_t cardType) {
  switch (cardType) {
    case CARD_MMC: return "MMC";
    case CARD_SD: return "SDSC";
    case CARD_SDHC: return "SDHC/SDXC";
    default: return "unknown";
  }
}

bool testSd() {
  if (!SD.begin(SD_CS_PIN, SPI, SD_FREQUENCY_HZ)) {
    Serial.println("SD mount: FAIL");
    return false;
  }
  const uint8_t type = SD.cardType();
  if (type == CARD_NONE) {
    Serial.println("SD card detect: FAIL");
    return false;
  }
  Serial.printf("SD card: %s, size: %llu MiB\n", cardTypeName(type),
                SD.cardSize() / (1024ULL * 1024ULL));

  if (SD.exists(TEST_FILE) && !SD.remove(TEST_FILE)) {
    Serial.println("SD stale test file cleanup: FAIL");
    return false;
  }
  File file = SD.open(TEST_FILE, FILE_WRITE);
  if (!file) {
    Serial.println("SD test file open: FAIL");
    return false;
  }
  file.println(TEST_CONTENT);
  file.close();

  file = SD.open(TEST_FILE, FILE_READ);
  if (!file) {
    Serial.println("SD test file read: FAIL");
    return false;
  }
  String value = file.readStringUntil('\n');
  file.close();
  value.trim();
  if (value != TEST_CONTENT) {
    Serial.println("SD readback: FAIL");
    return false;
  }
  if (!SD.remove(TEST_FILE)) {
    Serial.println("SD cleanup: FAIL");
    return false;
  }
  Serial.println("SD read/write/readback/cleanup: PASS");
  return true;
}

void runTest() {
  Serial.println("\nFermentLab V2 hardware test: RTC + SD (no TCA)");
  const bool rtcPassed = testRtc();
  const bool sdPassed = testSd();
  Serial.printf("RESULT RTC=%s SD=%s OVERALL=%s\n", rtcPassed ? "PASS" : "FAIL",
                sdPassed ? "PASS" : "FAIL",
                rtcPassed && sdPassed ? "PASS" : "FAIL");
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
  SPI.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
  Serial.printf("I2C SDA=GPIO%d SCL=GPIO%d; SD SCK=GPIO%d MISO=GPIO%d "
                "MOSI=GPIO%d CS=GPIO%d\n",
                I2C_SDA_PIN, I2C_SCL_PIN, SD_SCK_PIN, SD_MISO_PIN,
                SD_MOSI_PIN, SD_CS_PIN);
  runTest();
  Serial.println("Send 't' to run the combined test again");
}

void loop() {
  if (Serial.available() > 0) {
    const char command = static_cast<char>(Serial.read());
    while (Serial.available() > 0) {
      Serial.read();
    }
    if (command == 't' || command == 'T') {
      runTest();
      Serial.println("Send 't' to run the combined test again");
    }
  }
  delay(10);
}
