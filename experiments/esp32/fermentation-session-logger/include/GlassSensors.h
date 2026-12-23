#pragma once

#include <Arduino.h>
#include <DallasTemperature.h>
#include <OneWire.h>
#include <VL53L0X.h>
#include <VL53L4CD.h>

#include "Config.h"

// Una lettura completa di un vaso. NAN = dato che manca.
struct GlassReading {
  float heightMm = NAN;    // altezza dell'impasto
  float distanceMm = NAN;  // sensore -> impasto
  float doughC = NAN;
  float ambientC = NAN;
  float humidityPct = NAN;
};

enum class HeightSensor : uint8_t { Missing, VL53L0X_, VL53L4CD_ };

// Tutti i sensori, vaso per vaso. Con il multiplexer TCA9548A i vasi sono tre
// (canali 0, 1, 2); senza, e' il vecchio prototipo a un vaso solo.
// Un sensore staccato lascia un buco nel suo vaso e non ferma gli altri.
class GlassSensors {
 public:
  void begin();
  void service();  // da chiamare spesso: sonde e sensori da ritrovare

  size_t count() const { return muxSeen_ ? Config::MAX_GLASSES : 1; }
  void requireGlasses(size_t wanted) { if (wanted > 1) muxSeen_ = true; }
  HeightSensor heightSensor(size_t glass) const { return glasses_[glass].height; }
  bool ambientReady(size_t glass) const { return glasses_[glass].shtAddress != 0; }
  float doughTemperature(size_t glass) const { return glasses_[glass].doughC; }
  GlassReading read(size_t glass);

  // Tara: vaso vuoto con un foglio di carta sul fondo.
  bool tared(size_t glass) const;
  bool tare(size_t glass);

  // Le sonde stanno tutte sullo stesso filo: si riconoscono dal numero di
  // serie e vanno abbinate ai vasi una volta sola.
  size_t probeCount() const { return probeCount_; }
  float probeTemperature(size_t probe) const { return probeC_[probe]; }
  int probeOf(size_t glass) const;  // -1 se manca
  bool assignProbe(size_t glass, size_t probe);
  void keepProbeAssignment();  // fissa l'abbinamento usato finora
  void reserveSdPins() { sdPinsInUse_ = true; }
  bool probesConfirmed() const { return saved_.probesConfirmed; }

  bool muxPresent() const { return muxAddress_ != 0; }
  int sdaPin() const { return sda_; }
  int sclPin() const { return scl_; }
  int probePin() const { return probePin_; }

 private:
  struct Glass {
    HeightSensor height = HeightSensor::Missing;
    VL53L0X l0x;
    VL53L4CD l4cd;
    uint8_t shtAddress = 0;
    float doughC = NAN;
  };
  struct Saved {
    float emptyMm[Config::MAX_GLASSES];  // sensore -> fondo; 0 = mai tarato
    uint8_t probe[Config::MAX_GLASSES][8];  // tutto zero = non abbinata
    bool probesConfirmed;
    bool muxSeen;
  };

  bool save();
  void findBus();
  void findGlassSensors(size_t glass);
  bool selectGlass(size_t glass);
  void releaseBus();
  bool answers(uint8_t address);
  float readDistance(Glass& glass);
  void readAmbient(Glass& glass, GlassReading& reading);
  void findProbes();
  void serviceProbes();

  Glass glasses_[Config::MAX_GLASSES];
  Saved saved_ = {};
  bool muxSeen_ = false;
  bool sdPinsInUse_ = false;
  uint8_t muxAddress_ = 0;
  int sda_ = -1;
  int scl_ = -1;
  uint32_t lastSearchMs_ = 0;

  OneWire oneWire_;
  DallasTemperature dallas_;
  int probePin_ = -1;
  size_t probeCount_ = 0;
  uint8_t probeRom_[Config::MAX_PROBES][8] = {};
  float probeC_[Config::MAX_PROBES] = {};
  bool converting_ = false;
  uint32_t convertingSinceMs_ = 0;
};
