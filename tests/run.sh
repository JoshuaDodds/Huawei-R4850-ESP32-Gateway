#!/usr/bin/env bash
# Host unit tests: protocol codec and controller with a fake CAN transport. Needs g++ (C++17).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/esphome/components/huawei_r4850"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
g++ -std=c++17 -O1 -g -Wall -Wextra -Werror -Wconversion -Wno-sign-conversion \
  -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$SRC" "$ROOT/tests/test_main.cpp" "$SRC/controller.cpp" -o "$OUT/tests"
"$OUT/tests"
