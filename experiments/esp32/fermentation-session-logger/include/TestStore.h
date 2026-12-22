#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <FS.h>

#include <functional>
#include <vector>

#include "DoughTracker.h"

// Quello che il fornaio dice dell'impasto. Percentuali sulla farina.
struct Recipe {
  char name[41];
  char flour[61];
  char yeastType[12];  // fresh, dry, sourdough, none
  char notes[121];
  float hydrationPct;
  float yeastPct;
  uint16_t autolyseMin;

  void setDefault();
  bool fromJson(JsonObjectConst source);  // false se un numero e' assurdo
  void toJson(JsonObject target) const;
};

struct DoughTest {
  uint32_t startEpoch;
  uint32_t sequence;
  char sessionId[64];
  Recipe recipe;
  DoughTracker tracker;

  void begin(const Recipe& chosen, uint32_t epoch);
};

// Prova in corso, ultima ricetta e archivio delle prove finite, su LittleFS.
class TestStore {
 public:
  bool begin(fs::FS& filesystem);

  const Recipe& recipe() const { return recipe_; }
  bool saveRecipe(const Recipe& recipe);

  bool saveActive(const DoughTest& test);
  bool loadActive(DoughTest& test) const;
  void clearActive();

  bool archive(const DoughTest& test);
  bool load(uint32_t id, DoughTest& test) const;
  bool remove(uint32_t id);
  // Dalla piu' recente alla piu' vecchia.
  void forEach(const std::function<void(const DoughTest&)>& visit) const;

 private:
  std::vector<uint32_t> ids() const;

  fs::FS* filesystem_ = nullptr;
  Recipe recipe_;
};
