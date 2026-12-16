#include <Arduino.h>
#include <SD.h>
#include <SPI.h>

namespace {

constexpr int SD_SCK_PIN = 4;
constexpr int SD_MISO_PIN = 5;
constexpr int SD_MOSI_PIN = 6;
constexpr int SD_CS_PIN = 7;
constexpr uint32_t SD_FREQUENCY_HZ = 10000000;
constexpr char TEST_FILE[] = "/FERMENTLAB.TXT";
constexpr uint32_t SERIAL_WAIT_TIMEOUT_MS = 15000;

const char* cardTypeName(uint8_t cardType) {
  switch (cardType) {
    case CARD_MMC: return "MMC";
    case CARD_SD: return "SDSC";
    case CARD_SDHC: return "SDHC/SDXC";
    default: return "unknown";
  }
}

void runTest() {
  SPI.begin(SD_SCK_PIN, SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
  if (!SD.begin(SD_CS_PIN, SPI, SD_FREQUENCY_HZ)) {
    Serial.println("SD mount failed");
    return;
  }

  const uint8_t type = SD.cardType();
  if (type == CARD_NONE) {
    Serial.println("No SD card detected");
    return;
  }

  Serial.printf("Card: %s, size: %llu MiB\n", cardTypeName(type),
                SD.cardSize() / (1024ULL * 1024ULL));
  SD.remove(TEST_FILE);

  File file = SD.open(TEST_FILE, FILE_WRITE);
  if (!file) {
    Serial.println("Test file open failed");
    return;
  }
  file.println("FermentLab SD test");
  file.close();

  file = SD.open(TEST_FILE, FILE_READ);
  if (!file) {
    Serial.println("Test file read open failed");
    return;
  }
  String value = file.readStringUntil('\n');
  file.close();
  value.trim();

  if (value != "FermentLab SD test") {
    Serial.println("SD readback mismatch");
    return;
  }
  if (!SD.remove(TEST_FILE)) {
    Serial.println("SD test passed, cleanup failed");
    return;
  }
  Serial.println("SD read/write/cleanup test passed");
}

}  // namespace

void setup() {
  Serial.begin(115200);
  const uint32_t waitStartedMs = millis();
  while (!Serial && millis() - waitStartedMs < SERIAL_WAIT_TIMEOUT_MS) {
    delay(10);
  }
  delay(250);
  Serial.println("FermentLab V2 hardware test: SD card");
  Serial.printf("SCK=GPIO%d MISO=GPIO%d MOSI=GPIO%d CS=GPIO%d\n", SD_SCK_PIN,
                SD_MISO_PIN, SD_MOSI_PIN, SD_CS_PIN);
  runTest();
  Serial.println("Send 't' to run the SD test again");
}

void loop() {
  if (Serial.available() > 0) {
    const char command = static_cast<char>(Serial.read());
    while (Serial.available() > 0) {
      Serial.read();
    }
    if (command == 't' || command == 'T') {
      runTest();
      Serial.println("Send 't' to run the SD test again");
    }
  }
  delay(10);
}
