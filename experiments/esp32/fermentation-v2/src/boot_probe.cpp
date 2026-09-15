#include <Arduino.h>
#include <esp32-hal-rgb-led.h>

#include <cstdio>

namespace {

constexpr uint8_t RGB_LED_PIN = 21;
constexpr uint32_t HEARTBEAT_INTERVAL_MS = 1000;
bool ledOn = false;

}  // namespace

void setup() {
  printf("FermentLab ESP32-S3-Zero boot probe\n");
  fflush(stdout);
}

void loop() {
  ledOn = !ledOn;
  neopixelWrite(RGB_LED_PIN, ledOn ? 8 : 0, 0, 0);
  printf("boot probe heartbeat\n");
  fflush(stdout);
  delay(HEARTBEAT_INTERVAL_MS);
}
