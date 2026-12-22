#pragma once

// Il cervello del FermentLab: riceve altezza e temperature, restituisce
// quanto e' cresciuto l'impasto, se sta in frigo e quando e' raddoppiato.
// Niente Arduino qui dentro: si prova sul PC con test/run.sh.

#include <cstddef>
#include <cstdint>

constexpr size_t CURVE_POINTS = 240;
constexpr size_t MAX_PHASES = 8;

enum class DoughState : uint8_t {
  Measuring,   // non c'e' ancora la misura di partenza
  InFridge,
  NotStarted,  // fuori dal frigo, crescita sotto il 5%
  Growing,
  Doubled,
  Stalled,
  Falling,     // passato il picco
};

struct PhaseSummary {
  bool fridge;
  uint32_t startMin;
  uint32_t endMin;
  float gainPct;    // punti di crescita guadagnati nella fase
  float doughTempC; // media, NAN se manca la sonda
};

// Struttura piatta: viene salvata su flash cosi' com'e'.
class DoughTracker {
 public:
  void reset();
  void add(uint32_t minute, float heightMm, float doughC, float ambientC);

  DoughState state() const;
  bool hasBaseline() const { return baselineMm > 0; }
  bool inFridge() const { return phaseCount > 0 && phases[phaseCount - 1].fridge; }
  uint32_t minutes() const { return lastMin; }
  float growthPct() const { return toGrowth(smoothMm); }
  float peakPct() const { return toGrowth(peakMm); }
  int32_t doubledAt() const { return doubledMin; }
  float ratePerHour() const;        // NAN se non si sa ancora
  int32_t minutesToDouble() const;  // -1 se una stima non avrebbe senso
  bool blind() const { return missedReadings >= 5; }

  size_t phaseTotal() const { return phaseCount; }
  PhaseSummary phase(size_t index) const;

  uint32_t curveStepMin() const { return curveStep; }
  size_t curveSize() const;
  float curveGrowth(size_t index) const;  // NAN dove manca

  void sentence(char* out, size_t size) const;  // frase per la prova in corso
  void result(char* out, size_t size) const;    // il dato finale

 private:
  static constexpr size_t SMOOTH = 5;
  static constexpr size_t TEMP_RING = 45;

  struct Phase {
    uint32_t startMin;
    uint8_t fridge;
  };

  float toGrowth(float mm) const;
  float heightAt(uint32_t minute) const;
  void trackPlace(uint32_t minute, float tempC);
  void storeCurve(uint32_t minute, float doughC);

  uint32_t lastMin;
  float baselineMm;
  float smoothMm;
  float peakMm;
  int32_t doubledMin;
  uint32_t missedReadings;

  float recent[SMOOTH];
  uint32_t recentCount;

  uint32_t phaseCount;
  Phase phases[MAX_PHASES];
  int32_t changeSince;
  float tempRing[TEMP_RING];
  uint32_t tempRingMin[TEMP_RING];
  uint32_t tempCount;

  uint32_t curveStep;
  uint16_t curveHeight[CURVE_POINTS];  // decimi di mm, 0 = manca
  int16_t curveTemp[CURVE_POINTS];     // decimi di grado, NO_TEMP = manca
};

// "45 min", "6 h", "6 h 20"
void formatDuration(uint32_t minutes, char* out, size_t size);
