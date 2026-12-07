#!/bin/sh
# Host unit tests for lib/halo_core (protocol codec, poll scheduler, alerts, M-Gauge frames, demo ECU).
# Needs only g++. Usage: firmware/halo-hub/test/run_tests.sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${TMPDIR:-/tmp}/halo-hub-tests
g++ -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -I"$HERE/../lib/halo_core" -I"$HERE/../../common" \
  "$HERE/test_main.cpp" "$HERE"/../lib/halo_core/*.cpp -o "$OUT"
"$OUT"
