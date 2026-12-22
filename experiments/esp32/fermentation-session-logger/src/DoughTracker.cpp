#include "DoughTracker.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

// Tutte le soglie stanno qui.
constexpr float FRIDGE_ENTER_C = 10.0f;
constexpr float FRIDGE_LEAVE_C = 14.0f;
constexpr uint32_t PLACE_CONFIRM_MIN = 10;   // la porta aperta non conta
constexpr float PLATEAU_MARGIN_C = 2.0f;
constexpr uint32_t SETTLE_MIN = 120;         // l'impasto si siede nel vaso
constexpr uint32_t RATE_WINDOW_MIN = 60;
constexpr float STARTED_PCT = 5.0f;
constexpr int16_t NO_TEMP = INT16_MIN;

}  // namespace

void formatDuration(uint32_t minutes, char* out, size_t size) {
  // Al fornaio non serve il minuto: 5 minuti, o l'ora intera sopra le 10 h.
  const uint32_t step = minutes >= 600 ? 60 : 5;
  minutes = (minutes + step / 2) / step * step;
  const unsigned long h = minutes / 60;
  const unsigned long m = minutes % 60;
  if (h == 0) {
    snprintf(out, size, "%lu\u00a0min", m);
  } else if (m == 0) {
    snprintf(out, size, "%lu\u00a0h", h);
  } else {
    snprintf(out, size, "%lu\u00a0h\u00a0%02lu", h, m);
  }
}

void DoughTracker::reset() {
  lastMin = 0;
  baselineMm = 0;
  smoothMm = 0;
  peakMm = 0;
  doubledMin = -1;
  missedReadings = 0;
  recentCount = 0;
  phaseCount = 0;
  changeSince = -1;
  tempCount = 0;
  curveStep = 4;
  std::fill(recent, recent + SMOOTH, 0.0f);
  std::fill(phases, phases + MAX_PHASES, Phase{0, 0});
  std::fill(tempRing, tempRing + TEMP_RING, 0.0f);
  std::fill(tempRingMin, tempRingMin + TEMP_RING, 0U);
  std::fill(curveHeight, curveHeight + CURVE_POINTS, uint16_t{0});
  std::fill(curveTemp, curveTemp + CURVE_POINTS, NO_TEMP);
}

void DoughTracker::add(uint32_t minute, float heightMm, float doughC,
                       float ambientC) {
  // Un ritocco dell'orologio non deve mai far tornare indietro la prova.
  minute = std::max(minute, lastMin);
  lastMin = minute;

  const bool seen = std::isfinite(heightMm) && heightMm > 0;
  missedReadings = seen ? 0 : missedReadings + 1;
  if (seen) {
    recent[recentCount++ % SMOOTH] = heightMm;
    const size_t n = std::min<size_t>(recentCount, SMOOTH);
    if (n >= 3) {
      float sorted[SMOOTH];
      std::copy(recent, recent + n, sorted);
      std::sort(sorted, sorted + n);
      smoothMm = n % 2 ? sorted[n / 2]
                       : (sorted[n / 2 - 1] + sorted[n / 2]) / 2;
      // Partenza = punto piu' basso delle prime due ore: appena messo nel
      // vaso l'impasto si allarga e cala, e quel calo non e' lievitazione.
      if (baselineMm <= 0 || (minute <= SETTLE_MIN && smoothMm < baselineMm)) {
        baselineMm = smoothMm;
      }
      peakMm = std::max(peakMm, smoothMm);
      if (doubledMin < 0 && growthPct() >= 100) {
        doubledMin = static_cast<int32_t>(minute);
      }
    }
  }
  storeCurve(minute, doughC);
  // Se manca il sensore ambiente basta la sonda: la massa e' poca e segue.
  trackPlace(minute, std::isfinite(ambientC) ? ambientC : doughC);
}

void DoughTracker::storeCurve(uint32_t minute, float doughC) {
  while (minute / curveStep >= CURVE_POINTS) {
    for (size_t i = 0; i < CURVE_POINTS / 2; ++i) {
      const uint16_t a = curveHeight[2 * i], b = curveHeight[2 * i + 1];
      const int16_t t = curveTemp[2 * i], u = curveTemp[2 * i + 1];
      curveHeight[i] = a && b ? (a + b) / 2 : std::max(a, b);
      curveTemp[i] = t != NO_TEMP && u != NO_TEMP ? (t + u) / 2 : std::max(t, u);
    }
    std::fill(curveHeight + CURVE_POINTS / 2, curveHeight + CURVE_POINTS,
              uint16_t{0});
    std::fill(curveTemp + CURVE_POINTS / 2, curveTemp + CURVE_POINTS, NO_TEMP);
    curveStep *= 2;
  }
  const size_t i = minute / curveStep;
  if (missedReadings == 0 && smoothMm > 0) {
    curveHeight[i] = static_cast<uint16_t>(smoothMm * 10 + 0.5f);
  }
  if (std::isfinite(doughC)) {
    curveTemp[i] = static_cast<int16_t>(std::lround(doughC * 10));
  }
}

void DoughTracker::trackPlace(uint32_t minute, float tempC) {
  if (!std::isfinite(tempC)) return;
  tempRing[tempCount % TEMP_RING] = tempC;
  tempRingMin[tempCount % TEMP_RING] = minute;
  ++tempCount;

  if (phaseCount == 0) {
    phases[0] = Phase{0, static_cast<uint8_t>(tempC <= FRIDGE_ENTER_C)};
    phaseCount = 1;
    return;
  }

  const bool fridge = inFridge();
  const bool changed = fridge ? tempC >= FRIDGE_LEAVE_C : tempC <= FRIDGE_ENTER_C;
  if (!changed) {
    changeSince = -1;
    return;
  }
  if (changeSince < 0) changeSince = static_cast<int32_t>(minute);
  if (minute - static_cast<uint32_t>(changeSince) < PLACE_CONFIRM_MIN) return;
  changeSince = -1;

  // Il cambio e' confermato adesso, ma e' iniziato prima: torno indietro fino
  // a quando la temperatura ha lasciato il valore stabile precedente.
  const uint32_t phaseStart = phases[phaseCount - 1].startMin;
  const size_t n = std::min<size_t>(tempCount, TEMP_RING);
  float plateau = tempC;
  for (size_t i = 0; i < n; ++i) {
    if (tempRingMin[i] < phaseStart) continue;
    plateau = fridge ? std::min(plateau, tempRing[i])
                     : std::max(plateau, tempRing[i]);
  }
  uint32_t started = minute;
  for (size_t back = 1; back <= n; ++back) {
    const size_t i = (tempCount - back) % TEMP_RING;
    const bool left = fridge ? tempRing[i] > plateau + PLATEAU_MARGIN_C
                             : tempRing[i] < plateau - PLATEAU_MARGIN_C;
    if (tempRingMin[i] < phaseStart || !left) break;
    started = tempRingMin[i];
  }

  const uint8_t next = fridge ? 0 : 1;
  if (phaseCount == 1 && started < 20) {
    phases[0].fridge = next;  // avviato e messo subito a posto: e' una fase sola
  } else if (phaseCount < MAX_PHASES) {
    phases[phaseCount++] = Phase{started, next};
  } else {
    phases[phaseCount - 1].fridge = next;
  }
}

float DoughTracker::toGrowth(float mm) const {
  return baselineMm > 0 ? (mm / baselineMm - 1.0f) * 100.0f : 0.0f;
}

float DoughTracker::heightAt(uint32_t minute) const {
  const size_t index = std::min<size_t>(minute / curveStep, CURVE_POINTS - 1);
  for (size_t d = 0; d < 4; ++d) {
    if (index + d < CURVE_POINTS && curveHeight[index + d]) {
      return curveHeight[index + d] / 10.0f;
    }
    if (index >= d && curveHeight[index - d]) return curveHeight[index - d] / 10.0f;
  }
  return NAN;
}

float DoughTracker::ratePerHour() const {
  if (!hasBaseline() || blind() || phaseCount == 0 ||
      lastMin < phases[phaseCount - 1].startMin + RATE_WINDOW_MIN) {
    return NAN;
  }
  // Il punto di curva copre curveStep minuti: uso il tempo reale tra i due.
  const uint32_t from = (lastMin - RATE_WINDOW_MIN) / curveStep;
  const uint32_t to = lastMin / curveStep;
  const float before = heightAt(from * curveStep);
  if (to <= from || !std::isfinite(before)) return NAN;
  return (smoothMm - before) / baselineMm * 100.0f * 60.0f /
         static_cast<float>((to - from) * curveStep);
}

int32_t DoughTracker::minutesToDouble() const {
  const float rate = ratePerHour();
  const float growth = growthPct();
  if (inFridge() || doubledMin >= 0 || growth < 10 || !std::isfinite(rate) ||
      rate < 5) {
    return -1;
  }
  const float minutes = (100 - growth) / rate * 60;
  if (minutes > 12 * 60) return -1;
  return std::max(15, static_cast<int>(std::lround(minutes / 15)) * 15);
}

DoughState DoughTracker::state() const {
  if (!hasBaseline()) return DoughState::Measuring;
  if (inFridge()) return DoughState::InFridge;
  const float growth = growthPct();
  const float peak = peakPct();
  const float rate = ratePerHour();
  if (peak >= 20 && growth <= peak - std::max(8.0f, peak * 0.1f) && rate < 0) {
    return DoughState::Falling;
  }
  if (doubledMin >= 0) return DoughState::Doubled;
  if (growth < STARTED_PCT) return DoughState::NotStarted;
  if (peak >= 20 && rate < 3 &&
      lastMin >= phases[phaseCount - 1].startMin + 90) {
    return DoughState::Stalled;
  }
  return DoughState::Growing;
}

PhaseSummary DoughTracker::phase(size_t index) const {
  PhaseSummary out{};
  out.fridge = phases[index].fridge;
  out.startMin = phases[index].startMin;
  out.endMin = index + 1 < phaseCount ? phases[index + 1].startMin : lastMin;
  const float from = index == 0 ? baselineMm : heightAt(out.startMin);
  const float to = index + 1 < phaseCount ? heightAt(out.endMin) : smoothMm;
  out.gainPct = hasBaseline() ? toGrowth(to) - toGrowth(from) : NAN;
  float sum = 0;
  size_t count = 0;
  for (size_t i = out.startMin / curveStep;
       i < CURVE_POINTS && i * curveStep <= out.endMin; ++i) {
    if (curveTemp[i] == NO_TEMP) continue;
    sum += curveTemp[i] / 10.0f;
    ++count;
  }
  out.doughTempC = count ? sum / count : NAN;
  return out;
}

size_t DoughTracker::curveSize() const {
  return hasBaseline()
             ? std::min<size_t>(lastMin / curveStep + 1, CURVE_POINTS)
             : 0;
}

float DoughTracker::curveGrowth(size_t index) const {
  return curveHeight[index] ? toGrowth(curveHeight[index] / 10.0f) : NAN;
}

void DoughTracker::sentence(char* out, size_t size) const {
  char time[24];
  if (blind()) {
    snprintf(out, size, smoothMm > 125
                            ? "L'impasto è arrivato in cima al vaso."
                            : "Non vedo l'impasto: controlla che il sensore sia "
                              "pulito e dritto sul vaso.");
    return;
  }
  switch (state()) {
    case DoughState::Measuring:
      snprintf(out, size, "Prendo la misura di partenza, qualche minuto.");
      return;
    case DoughState::InFridge:
      formatDuration(lastMin - phases[phaseCount - 1].startMin, time, sizeof(time));
      snprintf(out, size, "In frigo da %s.", time);
      return;
    case DoughState::NotStarted:
      snprintf(out, size, "Non è ancora partito.");
      return;
    case DoughState::Growing: {
      const int32_t left = minutesToDouble();
      if (left > 0) {
        formatDuration(static_cast<uint32_t>(left), time, sizeof(time));
        snprintf(out, size, "Cresce. Raddoppia tra circa %s.", time);
      } else {
        snprintf(out, size, "Cresce.");
      }
      return;
    }
    case DoughState::Doubled:
      result(out, size);
      return;
    case DoughState::Stalled:
      snprintf(out, size, "Si è fermato.");
      return;
    case DoughState::Falling:
      snprintf(out, size, "Ha passato il picco e sta calando.");
      return;
  }
}

void DoughTracker::result(char* out, size_t size) const {
  char time[24];
  if (!hasBaseline()) {
    snprintf(out, size, "Nessuna misura.");
    return;
  }
  if (doubledMin < 0) {
    snprintf(out, size, "Massimo %+.0f%%", static_cast<double>(peakPct()));
    return;
  }
  const uint32_t at = static_cast<uint32_t>(doubledMin);
  size_t p = 0;
  while (p + 1 < phaseCount && phases[p + 1].startMin <= at) ++p;
  if (p > 0 && !phases[p].fridge) {
    formatDuration(at - phases[p].startMin, time, sizeof(time));
    snprintf(out, size, "Raddoppiato %s dopo il frigo", time);
  } else {
    formatDuration(at, time, sizeof(time));
    snprintf(out, size, "Raddoppiato in %s", time);
  }
}
