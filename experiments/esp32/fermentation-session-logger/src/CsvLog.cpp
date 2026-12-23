#include "CsvLog.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace {

struct Writer {
  char* out;
  size_t size;
  size_t used = 0;
  bool ok = true;

  void add(const char* format, ...) {
    if (!ok) return;
    va_list args;
    va_start(args, format);
    const int n = vsnprintf(out + used, size - used, format, args);
    va_end(args);
    if (n < 0 || static_cast<size_t>(n) >= size - used) {
      ok = false;
    } else {
      used += static_cast<size_t>(n);
    }
  }
  void number(float value, int decimals) {
    const size_t from = used;
    if (std::isfinite(value)) add("%.*f", decimals, static_cast<double>(value));
    for (size_t i = from; ok && i < used; ++i) {
      if (out[i] == '.') out[i] = ',';
    }
  }
  void text(const char* value) {
    const size_t from = used;
    // Un testo che inizia con = + - @ Excel lo prende per una formula.
    if (*value != '\0' && strchr("=+-@", *value) != nullptr) add(" ");
    add("%s", value);
    for (size_t i = from; ok && i < used; ++i) {
      if (out[i] == ';' || out[i] == '"' || out[i] == '\n' || out[i] == '\r') {
        out[i] = ' ';
      }
    }
  }
  size_t done() const { return ok ? used : 0; }
};

}  // namespace

size_t csvHeader(char* out, size_t size, const CsvHeader& h) {
  Writer w{out, size};
  w.add("\xEF\xBB\xBFvaso;%u\r\nnome;", h.glass);
  w.text(h.name);
  w.add("\r\nfarina;");
  w.text(h.flour);
  w.add("\r\nacqua_pct;");
  w.number(h.hydrationPct, 1);
  w.add("\r\nlievito;%s\r\nlievito_pct;", h.yeastType);
  w.number(h.yeastPct, 3);
  w.add("\r\nautolisi_min;%u\r\nnote;", h.autolyseMin);
  w.text(h.notes);
  w.add("\r\ninizio_epoch;%lu\r\nsessione;%s\r\nscheda;%s\r\n\r\n",
        static_cast<unsigned long>(h.startEpoch), h.sessionId, h.deviceId);
  w.add("ora;minuti;altezza_mm;crescita_pct;impasto_c;ambiente_c;umidita_pct;"
        "distanza_mm;posto;numero;epoch\r\n");
  return w.done();
}

size_t csvRow(char* out, size_t size, const CsvRow& r) {
  Writer w{out, size};
  w.add("%s;%lu;", r.localTime, static_cast<unsigned long>(r.minutes));
  w.number(r.heightMm, 2);
  w.add(";");
  w.number(r.growthPct, 1);
  w.add(";");
  w.number(r.doughC, 2);
  w.add(";");
  w.number(r.ambientC, 2);
  w.add(";");
  w.number(r.humidityPct, 1);
  w.add(";");
  w.number(r.distanceMm, 2);
  w.add(";%s;%lu;%lu\r\n", r.fridge ? "frigo" : "fuori",
        static_cast<unsigned long>(r.sequence),
        static_cast<unsigned long>(r.epoch));
  return w.done();
}
