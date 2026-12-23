#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>
#include <FS.h>

#include <functional>
#include <vector>

#include "Config.h"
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
  uint32_t glass;  // da 0
  uint32_t sequence;
  char sessionId[64];
  Recipe recipe;
  DoughTracker tracker;

  // Unico anche tra prove partite nello stesso istante.
  uint64_t id() const { return static_cast<uint64_t>(startEpoch) * 4 + glass; }
  void begin(uint32_t glassIndex, const Recipe& chosen, uint32_t epoch);
};

// Per ogni vaso la prova in corso e la ricetta preparata; poi l'archivio delle
// prove finite: sulla card tutte, nella memoria interna le ultime.
class TestStore {
 public:
  bool begin(fs::FS& filesystem);

  const Recipe& recipe(size_t glass) const { return recipes_[glass]; }
  bool saveRecipe(size_t glass, const Recipe& recipe);

  void forgetLabels(size_t glass);  // nome e note valgono per una prova sola

  bool saveActive(const DoughTest& test);
  bool loadActive(size_t glass, DoughTest& test) const;
  void clearActive(size_t glass);

  // Card presente: si legge e scrive anche li', e si ricopiano le prove finite
  // mentre mancava. nullptr = card assente.
  void setCard(fs::FS* card);

  bool archive(const DoughTest& test);
  bool load(uint64_t id, DoughTest& test) const;
  bool remove(uint64_t id);
  // Dalla piu' recente alla piu' vecchia, al massimo limit, precedenti a before
  // (0 = dall'inizio).
  void forEach(uint64_t before, size_t limit,
               const std::function<void(const DoughTest&)>& visit) const;

 private:
  std::vector<uint64_t> idsOn(fs::FS* where) const;

  fs::FS* filesystem_ = nullptr;
  fs::FS* card_ = nullptr;
  Recipe recipes_[Config::MAX_GLASSES];
};
