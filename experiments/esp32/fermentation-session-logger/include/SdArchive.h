#pragma once

#include <Arduino.h>
#include <FS.h>

#include <functional>

#include "GlassSensors.h"
#include "TestStore.h"

// La microSD: la garanzia. Ogni misura di ogni vaso finisce in un file CSV
// appena presa, con o senza Wi-Fi. Se la card manca o si guasta le prove vanno
// avanti sulla memoria interna, e la card viene riprovata da sola.
class SdArchive {
 public:
  // allowed = false se quei pin servono ad altro in questo cablaggio.
  void begin(bool allowed);
  void service();

  bool ready() const { return ready_; }
  bool allowed() const { return allowed_; }
  // true una volta sola dopo ogni card trovata.
  bool justMounted();
  void failed();  // chi scrive sulla card e non ci riesce lo dice qui
  fs::FS& filesystem();

  bool append(const DoughTest& test, const GlassReading& reading,
              const char* deviceId, time_t now);
  void finish(const DoughTest& test);

  uint64_t freeBytes() const;
  void forEachFile(const std::function<void(const char*, size_t)>& visit);
  File openFile(const String& name);  // File vuoto se il nome non va bene

 private:
  void mount();
  bool writeRow(const DoughTest& test, const GlassReading& reading,
                const char* deviceId, time_t now);

  bool allowed_ = false;
  bool ready_ = false;
  bool justMounted_ = false;
  uint32_t lastTryMs_ = 0;
};
