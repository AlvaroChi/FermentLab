// T00 — ESP32-S3-Zero alone, nothing connected to the headers.
//
// Checks chip, flash, PSRAM, native USB serial, the onboard WS2812 and the
// GPIOs planned for I2C and OneWire (internal pull-up/pull-down: a pin that
// does not follow is shorted or loaded). Prints PASS/FAIL per check, then
// cycles the LED colours with a heartbeat every two seconds.

#include <Arduino.h>
#include <esp_chip_info.h>
#include <esp_flash.h>
#include <esp_mac.h>

namespace {

constexpr int LED_PIN = 21;
constexpr uint32_t EXPECTED_FLASH_BYTES = 4UL * 1024UL * 1024UL;
constexpr uint32_t EXPECTED_PSRAM_BYTES = 2UL * 1024UL * 1024UL;

// GPIO1/2/4 from the KiCad draft, GPIO8/9 from the first I2C scanner.
struct PinUnderTest {
  int gpio;
  const char* role;
};
constexpr PinUnderTest PINS[] = {
    {1, "I2C SDA (KiCad)"},  {2, "I2C SCL (KiCad)"}, {4, "OneWire (KiCad)"},
    {8, "I2C SDA (scanner)"}, {9, "I2C SCL (scanner)"},
};

unsigned passed = 0;
unsigned failed = 0;

void report(bool ok, const char* name, const String& detail) {
  ok ? ++passed : ++failed;
  Serial.printf("[%s] %-22s %s\n", ok ? "PASS" : "FAIL", name, detail.c_str());
}

const char* resetReasonText(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    case ESP_RST_USB: return "USB";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    default: return "other";
  }
}

bool pinFollowsPulls(int gpio, int& lowRead, int& highRead) {
  pinMode(gpio, INPUT_PULLDOWN);
  delay(5);
  lowRead = digitalRead(gpio);
  pinMode(gpio, INPUT_PULLUP);
  delay(5);
  highRead = digitalRead(gpio);
  pinMode(gpio, INPUT);
  return lowRead == LOW && highRead == HIGH;
}

void runChecks() {
  Serial.println();
  Serial.println("=== FermentLab V2 · T00 scheda ESP32-S3-Zero ===");
  Serial.println("Niente collegato ai pin. Solo USB.");
  Serial.println();

  esp_chip_info_t chip;
  esp_chip_info(&chip);
  const String model = ESP.getChipModel();
  report(model.indexOf("ESP32-S3") >= 0 && chip.cores == 2, "chip",
         model + " rev " + String(chip.revision) + ", " +
             String(chip.cores) + " core, " + String(ESP.getCpuFreqMHz()) +
             " MHz");

  uint32_t flashBytes = 0;
  esp_flash_get_physical_size(nullptr, &flashBytes);
  report(flashBytes >= EXPECTED_FLASH_BYTES, "flash",
         String(flashBytes / 1024) + " KB fisici (attesi >= 4096 KB)");

  const uint32_t psram = psramFound() ? ESP.getPsramSize() : 0;
  report(psram >= EXPECTED_PSRAM_BYTES * 9 / 10, "PSRAM",
         psram ? String(psram / 1024) + " KB (attesi ~2048 KB, S3FH4R2)"
               : String("non trovata (attesi 2 MB, S3FH4R2)"));

  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  Serial.printf("[INFO] %-22s %02X:%02X:%02X:%02X:%02X:%02X\n", "MAC Wi-Fi",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

  const esp_reset_reason_t reason = esp_reset_reason();
  report(reason != ESP_RST_PANIC && reason != ESP_RST_BROWNOUT &&
             reason != ESP_RST_INT_WDT && reason != ESP_RST_TASK_WDT,
         "ultimo reset", resetReasonText(reason));

  report(ESP.getFreeHeap() > 200000, "heap libero",
         String(ESP.getFreeHeap() / 1024) + " KB");

  for (const PinUnderTest& pin : PINS) {
    int low = -1;
    int high = -1;
    const bool ok = pinFollowsPulls(pin.gpio, low, high);
    char name[24];
    snprintf(name, sizeof(name), "GPIO%d", pin.gpio);
    report(ok, name,
           String(pin.role) + ": pull-down=" + low + " pull-up=" + high +
               (ok ? "" : "  <- pin cortocircuitato o caricato"));
  }

  Serial.println();
  Serial.printf("Risultato: %u PASS, %u FAIL\n", passed, failed);
  Serial.println("LED: deve fare ROSSO, VERDE, BLU, BIANCO, spento.");
  Serial.println("Se i colori non corrispondono (es. rosso e verde scambiati) dimmelo.");
  Serial.println();
}

}  // namespace

void setup() {
  Serial.begin(115200);
  const uint32_t start = millis();
  while (!Serial && millis() - start < 5000) delay(10);
  delay(500);
  rgbLedWrite(LED_PIN, 0, 0, 0);
  runChecks();
}

void loop() {
  struct Colour {
    uint8_t r, g, b;
    const char* name;
  };
  static constexpr Colour COLOURS[] = {{40, 0, 0, "ROSSO"},
                                       {0, 40, 0, "VERDE"},
                                       {0, 0, 40, "BLU"},
                                       {30, 30, 30, "BIANCO"},
                                       {0, 0, 0, "spento"}};
  static size_t index = 0;

  const Colour& c = COLOURS[index];
  rgbLedWrite(LED_PIN, c.r, c.g, c.b);
  Serial.printf("uptime %5lus  LED %-7s heap %lu KB  (ripeti i test col tasto RESET)\n",
                static_cast<unsigned long>(millis() / 1000), c.name,
                static_cast<unsigned long>(ESP.getFreeHeap() / 1024));
  index = (index + 1) % (sizeof(COLOURS) / sizeof(COLOURS[0]));
  delay(2000);
}
