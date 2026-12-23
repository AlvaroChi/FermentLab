#pragma once

#include <Arduino.h>

namespace Config {

struct I2cPins {
  int sda;
  int scl;
};

constexpr size_t MAX_GLASSES = 3;
constexpr size_t MAX_PROBES = 6;

#if defined(FERMENTLAB_BOARD_ESP32) && \
    defined(FERMENTLAB_BOARD_S3_ZERO)
#error "Select only one FermentLab board profile"
#elif defined(FERMENTLAB_BOARD_ESP32)
constexpr char BOARD_PROFILE[] = "ESP32_CLASSIC";
constexpr I2cPins I2C_PINS[] = {{21, 22}};
constexpr int PROBE_PINS[] = {27};
constexpr int SD_SCK_PIN = -1;  // niente microSD sul primo prototipo
constexpr int SD_MISO_PIN = -1;
constexpr int SD_MOSI_PIN = -1;
constexpr int SD_CS_PIN = -1;
#if defined(FERMENTLAB_STATUS_LED_PIN)
constexpr int8_t STATUS_LED_PIN = FERMENTLAB_STATUS_LED_PIN;
#else
constexpr int8_t STATUS_LED_PIN = 2;
#endif
#elif defined(FERMENTLAB_BOARD_S3_ZERO)
constexpr char BOARD_PROFILE[] = "WAVESHARE_ESP32_S3_ZERO";
// Due cablaggi in giro: quello delle prove al banco (I2C 8/9, microSD 4-7) e
// quello dello schema KiCad e del primo prototipo (I2C 1/2, sonde 4). La scheda
// li prova e usa quello dove rispondono i sensori.
constexpr I2cPins I2C_PINS[] = {{8, 9}, {1, 2}};
constexpr int PROBE_PINS[] = {10, 4, 11, 12, 13, 1, 2, 3};
constexpr int SD_SCK_PIN = 4;
constexpr int SD_MISO_PIN = 5;
constexpr int SD_MOSI_PIN = 6;
constexpr int SD_CS_PIN = 7;
#if defined(FERMENTLAB_STATUS_LED_PIN)
constexpr int8_t STATUS_LED_PIN = FERMENTLAB_STATUS_LED_PIN;
#else
constexpr int8_t STATUS_LED_PIN = 21;
#endif
#else
#error "No FermentLab board profile selected by PlatformIO"
#endif

#if defined(FERMENTLAB_STATUS_LED_ACTIVE_HIGH)
constexpr bool STATUS_LED_ACTIVE_HIGH = FERMENTLAB_STATUS_LED_ACTIVE_HIGH != 0;
#else
constexpr bool STATUS_LED_ACTIVE_HIGH = true;
#endif

#if defined(FERMENTLAB_STATUS_LED_IS_NEOPIXEL)
constexpr bool STATUS_LED_IS_NEOPIXEL =
    FERMENTLAB_STATUS_LED_IS_NEOPIXEL != 0;
#elif defined(FERMENTLAB_BOARD_S3_ZERO)
constexpr bool STATUS_LED_IS_NEOPIXEL = true;
#else
constexpr bool STATUS_LED_IS_NEOPIXEL = false;
#endif

constexpr uint8_t DS18B20_RESOLUTION_BITS = 12;
constexpr uint32_t PROBE_PERIOD_MS = 2000;  // la conversione ne chiede 750
// 100 kHz is intentionally conservative for breadboards and longer jumpers.
constexpr uint32_t I2C_FREQUENCY_HZ = 100000;
constexpr uint16_t I2C_TRANSACTION_TIMEOUT_MS = 10;
constexpr uint32_t SERIAL_BAUD = 115200;
#if defined(FERMENTLAB_BOARD_S3_ZERO)
constexpr uint32_t STARTUP_UPLOAD_GRACE_MS = 8000;
#else
constexpr uint32_t STARTUP_UPLOAD_GRACE_MS = 500;
#endif

constexpr uint32_t SHT3X_MEASUREMENT_DELAY_MS = 20;

constexpr uint16_t SENSOR_TIMEOUT_MS = 500;
constexpr uint32_t SENSOR_RETRY_INTERVAL_MS = 15000;
constexpr uint32_t TIMING_BUDGET_MS = 50;
constexpr float SIGNAL_RATE_LIMIT_MCPS = 0.25f;

constexpr size_t WARMUP_READINGS = 2;
constexpr size_t FILTER_SAMPLE_COUNT = 7;
constexpr size_t MIN_VALID_SAMPLES = 5;
constexpr size_t MAX_SAMPLE_ATTEMPTS = 16;

constexpr uint16_t MIN_SENSOR_RANGE_MM = 5;
constexpr uint8_t DEVICE_STATUS_RANGE_COMPLETE = 11;

// Final-case calibration collected on 2026-08-04. Raw medians are mapped to
// distances measured from the smooth external datum of the enclosure. Linear
// interpolation preserves the measured close-range non-linearity caused by
// the recessed sensor and enclosure aperture.
struct DistanceCalibrationPoint {
  float rawMedianMm;
  float externalDistanceMm;
};

constexpr DistanceCalibrationPoint DISTANCE_CALIBRATION[] = {
    {73.000f, 10.0f},  {75.833f, 15.0f},  {79.000f, 20.0f},
    {81.333f, 25.0f},  {87.333f, 30.0f},  {94.000f, 35.0f},
    {98.200f, 40.0f},  {104.500f, 45.0f}, {109.500f, 50.0f},
    {114.500f, 55.0f}, {119.500f, 60.0f}, {124.000f, 65.0f},
    {129.667f, 70.0f}, {134.000f, 75.0f}, {138.000f, 80.0f},
    {143.000f, 85.0f}, {148.000f, 90.0f}, {152.000f, 95.0f},
    {157.333f, 100.0f}, {161.000f, 105.0f}, {166.000f, 110.0f},
    {171.000f, 115.0f}, {176.000f, 120.0f}, {181.000f, 125.0f},
    {184.500f, 130.0f}, {194.500f, 140.0f}, {200.000f, 145.0f},
    {203.333f, 150.0f}, {209.000f, 155.0f}, {213.500f, 160.0f},
};
constexpr size_t DISTANCE_CALIBRATION_COUNT =
    sizeof(DISTANCE_CALIBRATION) / sizeof(DISTANCE_CALIBRATION[0]);

// L'impasto si muove in ore: una misura ogni due minuti basta e avanza.
constexpr uint32_t READING_INTERVAL_S = 120;
constexpr uint32_t FIRST_READING_DELAY_MS = 10000;
constexpr uint32_t WIFI_TIMEOUT_MS = 20000;
constexpr uint32_t WIFI_RETRY_INITIAL_MS = 5000;
constexpr uint32_t WIFI_RETRY_MAX_MS = 60000;
constexpr uint32_t NTP_TIMEOUT_MS = 20000;
constexpr time_t MIN_VALID_EPOCH = 1704067200;  // 2024-01-01 UTC

// Persistent InfluxDB queue. A segment is deleted only after a successful
// HTTP response. Small segments bound RAM use and limit retransmission after
// a reset. Presence in this directory is the record's "not sent" state.
constexpr char TELEMETRY_QUEUE_DIRECTORY[] = "/influx-queue";
constexpr size_t TELEMETRY_SEGMENT_MAX_BYTES = 12 * 1024;
constexpr uint32_t INFLUX_HTTP_TIMEOUT_MS = 1200;
constexpr uint32_t INFLUX_RETRY_INITIAL_MS = 5000;
constexpr uint32_t INFLUX_RETRY_MAX_MS = 5 * 60 * 1000UL;
constexpr uint32_t INFLUX_SUCCESS_PAUSE_MS = 250;
// Spazio che la coda InfluxDB lascia sempre libero per prova e archivio.
constexpr size_t STORAGE_RESERVE_BYTES = 100 * 1024;

// LittleFS offset of the default.csv table used before the OTA layout.
constexpr uint32_t LEGACY_FS_PARTITION_ADDRESS = 0x290000;

// %u = numero del vaso, da 1.
constexpr char ACTIVE_TEST_FILE[] = "/prova-%u.bin";
constexpr char RECIPE_FILE[] = "/ricetta-%u.bin";
constexpr char PAST_TESTS_DIRECTORY[] = "/prove";
constexpr size_t PAST_TESTS_MAX = 45;  // solo memoria interna; la card le tiene tutte
constexpr size_t PAST_TESTS_PAGE = 30;

constexpr char CSV_DIRECTORY[] = "/misure";
constexpr uint32_t SD_FREQUENCY_HZ = 10000000;
constexpr uint32_t SD_RETRY_MS = 60000;

constexpr uint16_t WEB_SERVER_PORT = 80;
constexpr char WEB_HOSTNAME[] = "fermentlab";

// Setup access point for the /settings page when no configured network is
// reachable. WPA2 needs at least 8 characters.
constexpr char SETUP_AP_SSID_PREFIX[] = "FermentLab-Setup";
constexpr char SETUP_AP_PASSWORD[] = "fermentlab";
constexpr uint32_t SETUP_AP_AFTER_OFFLINE_MS = 60UL * 1000UL;
// Con la rete della scheda aperta cerco casa piu' di rado: ogni tentativo la
// disturba. Mai mentre c'e' un telefono collegato.
constexpr uint32_t WIFI_RETRY_WITH_AP_MS = 2UL * 60UL * 1000UL;
constexpr uint32_t SETUP_AP_CLOSE_AFTER_MS = 60UL * 1000UL;
constexpr uint32_t WEB_SERVER_RETRY_INTERVAL_MS = 1000;

// Physical distance from the enclosure datum to the inner vessel bottom.
// The optical bottom reading is deliberately not used because the curved or
// reflective empty vessel produced position-dependent results.
// Vale finche' il vaso non viene tarato dalla pagina tecnica.
constexpr float SENSOR_TO_CONTAINER_BOTTOM_MM = 148.0f;

constexpr char TIMEZONE[] = "CET-1CEST,M3.5.0/2,M10.5.0/3";
constexpr char NTP_SERVER_1[] = "pool.ntp.org";
constexpr char NTP_SERVER_2[] = "time.cloudflare.com";

}  // namespace Config
