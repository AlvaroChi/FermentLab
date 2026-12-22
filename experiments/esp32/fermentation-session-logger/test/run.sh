#!/bin/sh
# Prova la logica della lievitazione sul PC, senza scheda.
cd "$(dirname "$0")" || exit 1
out="$(mktemp)"
g++ -std=c++17 -Wall -Wextra -I../include -o "$out" test_dough_tracker.cpp ../src/DoughTracker.cpp && "$out"
status=$?
rm -f "$out"
exit $status
