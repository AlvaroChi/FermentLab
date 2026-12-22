// Prove del DoughTracker con impasti finti: si lanciano con test/run.sh.
#include "../include/DoughTracker.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <random>
#include <string>

static int failures = 0;
#define CHECK(cond, ...)                                  \
  do {                                                    \
    if (!(cond)) {                                        \
      ++failures;                                         \
      printf("  KO riga %d: %s  ", __LINE__, #cond);      \
      printf(__VA_ARGS__);                                \
      printf("\n");                                       \
    }                                                     \
  } while (0)

using Fn = std::function<double(double)>;  // argomento: ore

static std::string text(const DoughTracker& t, bool final) {
  char b[160];
  final ? t.result(b, sizeof b) : t.sentence(b, sizeof b);
  return b;
}

// Rumore da VL53L0X: 0.8 mm, piu' una lettura completamente sbagliata ogni 40.
static void run(DoughTracker& t, double hours, Fn growth, Fn amb, Fn dough,
                double base = 45, bool resetFirst = true, double from = 0) {
  static std::mt19937 rng(7);
  std::normal_distribution<double> noise(0, 0.8);
  if (resetFirst) t.reset();
  int n = 0;
  for (int m = int(from * 60); m <= hours * 60; m += 2) {
    const double h = m / 60.0;
    double mm = base * (1 + growth(h) / 100) + noise(rng);
    if (++n % 40 == 0) mm += 30;
    t.add(m, mm, dough(h), amb(h));
  }
}
static double logistic(double h, double mid, double k, double top) {
  return top / (1 + std::exp(-k * (h - mid)));
}

int main() {
  DoughTracker t;

  puts("ambiente, raddoppio verso le 5 h");
  auto g = [](double h) { return logistic(h, 5, 1.0, 200) - logistic(0, 5, 1.0, 200); };
  auto room = [](double) { return 23.0; };
  run(t, 4, g, room, room);
  CHECK(t.state() == DoughState::Growing, "%s", text(t, false).c_str());
  CHECK(t.minutesToDouble() >= 30 && t.minutesToDouble() <= 105, "%d", t.minutesToDouble());
  printf("  4 h: %+.0f%%  %s\n", t.growthPct(), text(t, false).c_str());
  run(t, 7, g, room, room);
  CHECK(abs(t.doubledAt() - 300) < 25, "%d", t.doubledAt());
  CHECK(t.phaseTotal() == 1 && !t.inFridge(), "%zu", t.phaseTotal());
  printf("  fine: %s\n", text(t, true).c_str());

  puts("frigo 24 h, poi fuori");
  auto place = [](double h) {  // 1 h fuori, 24 in frigo, poi fuori
    if (h < 1) return 22.0;
    if (h < 25) return 4 + 18 * std::exp(-(h - 1) * 4) + 0.7 * std::sin(h * 9);
    return 22 - 18 * std::exp(-(h - 25) * 4);
  };
  auto cold = [&](double h) {
    if (h < 25) return 12 * (1 - std::exp(-h / 4));
    return 12 + logistic(h, 28, 1.5, 170) - logistic(25, 28, 1.5, 170);
  };
  run(t, 20, cold, place, place);
  CHECK(t.state() == DoughState::InFridge, "%s", text(t, false).c_str());
  printf("  20 h: %+.0f%%  %s\n", t.growthPct(), text(t, false).c_str());
  run(t, 31, cold, place, place);
  CHECK(t.phaseTotal() == 3, "%zu", t.phaseTotal());
  for (size_t i = 0; i < t.phaseTotal(); ++i) {
    auto p = t.phase(i);
    printf("  %-8s %5.1f -> %5.1f h  %+.0f%%  %.1f gradi\n", p.fridge ? "frigo" : "ambiente",
           p.startMin / 60.0, p.endMin / 60.0, p.gainPct, p.doughTempC);
  }
  CHECK(std::abs(int(t.phase(1).startMin) - 60) <= 14, "%u", t.phase(1).startMin);
  CHECK(std::abs(int(t.phase(2).startMin) - 1500) <= 14, "%u", t.phase(2).startMin);
  CHECK(text(t, true).find("dopo il frigo") != std::string::npos, "%s", text(t, true).c_str());
  printf("  fine: %s\n", text(t, true).c_str());

  puts("avviato e messo subito in frigo: una fase sola");
  auto quick = [](double h) { return h < 0.1 ? 22.0 : 4 + 18 * std::exp(-(h - 0.1) * 4); };
  run(t, 12, [](double h) { return h; }, quick, quick);
  CHECK(t.phaseTotal() == 1 && t.inFridge(), "%zu", t.phaseTotal());

  puts("porta del frigo aperta 8 minuti: resta in frigo");
  auto door = [](double h) { return h > 6 && h < 6.13 ? 17.0 : 4.5; };
  run(t, 10, [](double) { return 0; }, door, door);
  CHECK(t.phaseTotal() == 1 && t.inFridge(), "%zu", t.phaseTotal());

  puts("dentro e fuori due volte");
  auto twice = [](double h) { return (h > 3 && h < 9) || (h > 12 && h < 20) ? 5.0 : 21.0; };
  run(t, 24, [](double h) { return h; }, twice, twice);
  CHECK(t.phaseTotal() == 5, "%zu", t.phaseTotal());

  puts("senza lievito: non parte");
  run(t, 24, [](double) { return 0; }, room, room);
  CHECK(t.state() == DoughState::NotStarted, "%s", text(t, false).c_str());
  CHECK(t.doubledAt() < 0 && t.growthPct() < 5, "%.1f", t.growthPct());

  puts("si siede nel vaso (-15%) prima di crescere");
  auto sag = [](double h) { return h < 1 ? -15 * h : -15 + (h - 1) * 20; };
  run(t, 4, sag, room, room);
  const double truth = (45 * 1.45) / (45 * 0.85) * 100 - 100;
  CHECK(std::abs(t.growthPct() - truth) < 8, "%.1f vs %.1f", t.growthPct(), truth);

  puts("picco e poi cala");
  auto fall = [](double h) { return h < 5 ? h * 26 : 130 - (h - 5) * 20; };
  run(t, 7, fall, room, room);
  CHECK(t.state() == DoughState::Falling, "%s", text(t, false).c_str());

  puts("si ferma al 60%");
  run(t, 12, [](double h) { return std::min(60.0, h * 12); }, room, room);
  CHECK(t.state() == DoughState::Stalled, "%s", text(t, false).c_str());
  CHECK(std::abs(t.peakPct() - 60) < 7, "%s", text(t, true).c_str());

  puts("72 h in frigo: la curva resta intera");
  run(t, 72, [](double h) { return h; }, [](double) { return 4.0; }, [](double) { return 4.0; });
  CHECK(t.curveSize() > 120 && t.curveSize() <= CURVE_POINTS, "%zu", t.curveSize());
  CHECK(std::abs(t.curveGrowth(t.curveSize() / 2) - 36) < 6, "%.1f", t.curveGrowth(t.curveSize() / 2));

  puts("corrente via 2 h: riparte da dov'era");
  run(t, 3, g, room, room);
  DoughTracker copy;
  std::memcpy(&copy, &t, sizeof t);
  run(copy, 7, g, room, room, 45, false, 5);
  CHECK(std::abs(copy.growthPct() - g(7)) < 10, "%.1f vs %.1f", copy.growthPct(), g(7));

  puts("senza sensore ambiente usa la sonda");
  run(t, 31, cold, [](double) { return NAN; }, place);
  CHECK(t.phaseTotal() == 3, "%zu", t.phaseTotal());

  puts("sensore coperto");
  run(t, 3, [](double) { return NAN; }, room, room);
  CHECK(t.state() == DoughState::Measuring && t.blind(), "%s", text(t, false).c_str());

  printf("sizeof(DoughTracker) = %zu\n%s\n", sizeof(DoughTracker),
         failures ? "FALLITO" : "TUTTO OK");
  return failures != 0;
}
