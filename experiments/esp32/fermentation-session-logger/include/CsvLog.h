#pragma once

// Righe dei file sulla microSD. Separatore ; e virgola decimale: si aprono con
// un doppio clic in Excel italiano o tedesco. Niente Arduino: si prova sul PC.

#include <cstddef>
#include <cstdint>

struct CsvHeader {
  const char* deviceId;
  const char* sessionId;
  const char* name;
  const char* flour;
  const char* yeastType;
  const char* notes;
  float hydrationPct;
  float yeastPct;
  unsigned autolyseMin;
  unsigned glass;  // da 1
  uint32_t startEpoch;
};

struct CsvRow {
  const char* localTime;
  uint32_t epoch;
  uint32_t sequence;
  uint32_t minutes;
  float heightMm;  // NAN = manca, cella vuota
  float growthPct;
  float doughC;
  float ambientC;
  float humidityPct;
  float distanceMm;
  bool fridge;
};

// Restituiscono i caratteri scritti, 0 se non ci stanno.
size_t csvHeader(char* out, size_t size, const CsvHeader& header);
size_t csvRow(char* out, size_t size, const CsvRow& row);
