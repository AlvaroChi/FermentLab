// Scrive un file come quello della microSD: test/run.sh lo fa poi leggere a
// tools/sd_to_influx.py, cosi' scheda e script restano d'accordo sul formato.
#include "../include/CsvLog.h"

#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
  if (argc != 2) return 2;
  FILE* f = fopen(argv[1], "wb");
  char line[900];
  CsvHeader h = {"ESP32-ABC", "20261223-121005-ESP32-ABC-V2", "Prova; \"uno\"",
                 "=Caputo, perché no", "fresh", "in montagna", 70, 0.2f, 30, 2,
                 1798024205};
  size_t n = csvHeader(line, sizeof line, h);
  if (n == 0 || csvHeader(line, 50, h) != 0) return 1;
  n = csvHeader(line, sizeof line, h);
  fwrite(line, 1, n, f);
  for (unsigned i = 0; i < 5; ++i) {
    CsvRow r = {"23.12.2026 12:10:15", 1798024215 + i * 120, i, i * 2, 41.25f, 3.5f,
                21.5f, i == 2 ? NAN : -1.25f, 48, 106.75f, i == 2};
    n = csvRow(line, sizeof line, r);
    if (n == 0) return 1;
    // L'ultima riga e' tagliata a meta', come dopo un blackout.
    fwrite(line, 1, i == 4 ? n / 2 : n, f);
  }
  fclose(f);
  return 0;
}
