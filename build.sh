#!/usr/bin/env bash
# Build and update the gateway firmware (ESP32-C5). Images go to firmware/ with the version in the name.
#
#   ./build.sh                 host tests, then build with esphome/secrets.yaml ->
#                              firmware/huawei-gateway-v<VERSION>.{factory,ota}.bin, .elf, .sha256
#                              Refuses if v<VERSION> was already built: bump the version first
#                              (python3 tools/bump_version.py), or FORCE=1 to rebuild the same one.
#   ./build.sh check           host tests + test compile with secrets.example.yaml in a temporary copy
#   ./build.sh test            host tests only (tests/run.sh)
#   ./build.sh ota [HOST]      send firmware/huawei-gateway-v<VERSION>.ota.bin over Wi-Fi (builds it
#                              first if missing). HOST defaults to $GATEWAY_HOST, then huawei-gateway.local.
#   ./build.sh logs [HOST]     follow the device log over Wi-Fi (native API)
#
# factory.bin is for the first flash over USB (ESPHome Web); ota.bin is for updates over Wi-Fi.
# The images contain the Wi-Fi, hotspot, OTA, API and web passwords: never share them.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
ESPHOME="$ROOT/venv/bin/esphome"
PY="$ROOT/venv/bin/python"
CONFIG=huawei-gateway.yaml
ESPHOME_VERSION=2026.12.0
OUT="$ROOT/firmware"
VERSION="$(cat "$ROOT/VERSION")"
NAME="huawei-gateway-v$VERSION"
SECRETS="$ROOT/esphome/secrets.yaml"

die() { echo "build.sh: $*" >&2; exit 1; }

[ -x "$ESPHOME" ] || die "ESPHome not found in venv/ (see docs/DEVELOPMENT.md)"
case "$("$ESPHOME" version)" in
  *"$ESPHOME_VERSION"*) ;;
  *) die "ESPHome $ESPHOME_VERSION required (pinned): $("$ESPHOME" version)" ;;
esac
python3 "$ROOT/tools/bump_version.py" --check >/dev/null || die "version copies differ: run python3 tools/bump_version.py --check"

host_tests() { "$ROOT/tests/run.sh"; }

check_secrets() {
  [ -f "$SECRETS" ] || die "esphome/secrets.yaml missing: copy secrets.example.yaml and fill it in"
  if grep -q -E 'change-me|YourHomeWifi' "$SECRETS"; then
    die "esphome/secrets.yaml still has example values (Wi-Fi or passwords)"
  fi
}

build() {
  check_secrets
  if [ -f "$OUT/$NAME.factory.bin" ] && [ "${FORCE:-0}" != 1 ]; then
    die "firmware v$VERSION already built: bump first (python3 tools/bump_version.py) so every build has its own version, or FORCE=1 ./build.sh"
  fi
  host_tests
  if [ -n "$(git -C "$ROOT" status --porcelain -- esphome web VERSION)" ]; then
    echo "build.sh: note: uncommitted changes in the firmware sources; the image is named v$VERSION anyway" >&2
  fi
  (cd "$ROOT/esphome" && "$ESPHOME" compile "$CONFIG")
  local b="$ROOT/esphome/.esphome/build/huawei-gateway/.pioenvs/huawei-gateway"
  [ -f "$b/firmware.factory.bin" ] || b="$ROOT/esphome/.esphome/build/huawei-gateway/build"
  mkdir -p "$OUT"
  cp "$b/firmware.factory.bin" "$OUT/$NAME.factory.bin"
  cp "$b/firmware.ota.bin" "$OUT/$NAME.ota.bin"
  cp "$b/firmware.elf" "$OUT/$NAME.elf"   # for decoding crash backtraces
  (cd "$OUT" && sha256sum "$NAME.factory.bin" "$NAME.ota.bin" > "$NAME.sha256")
  echo
  echo "Built v$VERSION:"
  ls -l "$OUT/$NAME".*
}

check() {
  host_tests
  tmp="$(mktemp -d)"   # global: the EXIT trap runs after this function returns
  trap 'rm -rf "$tmp"' EXIT
  cp -r "$ROOT/esphome" "$ROOT/web" "$tmp/"
  rm -rf "$tmp/esphome/.esphome" "$tmp/esphome/secrets.yaml"
  cp "$tmp/esphome/secrets.example.yaml" "$tmp/esphome/secrets.yaml"
  # the example's key placeholder is deliberately invalid: use a throwaway key for the test compile
  key="$(python3 -c 'import secrets,base64; print(base64.b64encode(secrets.token_bytes(32)).decode())')"
  sed -i "s|^api_encryption_key:.*|api_encryption_key: \"$key\"|" "$tmp/esphome/secrets.yaml"
  # reuse the build cache of the real build dir if present (much faster)
  [ -d "$ROOT/esphome/.esphome" ] && cp -r "$ROOT/esphome/.esphome" "$tmp/esphome/"
  (cd "$tmp/esphome" && "$ESPHOME" compile "$CONFIG")
  echo "build.sh: host tests and test compile OK (nothing kept)"
}

ota() {
  local host="$1"
  check_secrets
  [ -f "$OUT/$NAME.ota.bin" ] || build
  (cd "$ROOT/esphome" && "$ESPHOME" upload "$CONFIG" --device "$host" --file "$OUT/$NAME.ota.bin")
  echo "build.sh: waiting for v$VERSION to come back..."
  local user pass
  user="$(sed -n 's/^web_username: *"\(.*\)"/\1/p' "$SECRETS")"
  pass="$(sed -n 's/^web_password: *"\(.*\)"/\1/p' "$SECRETS")"
  for _ in $(seq 1 45); do
    sleep 2
    local st
    st="$(curl -s -m 3 -u "$user:$pass" "http://$host/api/v1/status" 2>/dev/null || true)"
    if [[ "$st" == *"\"version\":\"$VERSION\""* ]]; then
      echo "build.sh: device runs v$VERSION"
      return 0
    fi
  done
  die "device did not report v$VERSION within 90 s: check it (./build.sh logs, USB logs, or http://$host/)"
}

cmd="${1:-build}"
host="${2:-${GATEWAY_HOST:-huawei-gateway.local}}"
case "$cmd" in
  build) build ;;
  check) check ;;
  test) host_tests ;;
  ota) ota "$host" ;;
  logs) (cd "$ROOT/esphome" && "$ESPHOME" logs "$CONFIG" --device "$host") ;;
  -h|--help|help) sed -n '2,17p' "$0" | sed 's/^# \{0,1\}//' ;;
  *) die "unknown command '$cmd' (build, check, test, ota [HOST], logs [HOST])" ;;
esac
