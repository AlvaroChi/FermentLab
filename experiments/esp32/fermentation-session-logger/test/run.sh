#!/bin/sh
# Prova sul PC, senza scheda: la logica della lievitazione e il formato dei file.
cd "$(dirname "$0")" || exit 1
dir="$(mktemp -d)"
trap 'rm -rf "$dir"' EXIT
FLAGS="-std=c++17 -Wall -Wextra -I../include"
g++ $FLAGS -o "$dir/tracker" test_dough_tracker.cpp ../src/DoughTracker.cpp && "$dir/tracker" || exit 1
g++ $FLAGS -o "$dir/csv" test_csv.cpp ../src/CsvLog.cpp &&
  "$dir/csv" "$dir/2026-12-23_121005_vaso2.csv" &&
  python3 test_sd_to_influx.py "$dir"
