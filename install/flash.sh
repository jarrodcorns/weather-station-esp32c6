#!/usr/bin/env bash
# Sedgefield Wind - one-line USB installer for the ESP32-C6 (Linux / macOS)
#
#   curl -fsSL https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.sh | bash
#   curl -fsSL https://raw.githubusercontent.com/jarrodcorns/weather-station-esp32c6/main/install/flash.sh | bash -s -- --port /dev/ttyUSB0 --update
#
# Options:
#   --port DEV      serial port (default: auto-detect the single USB serial port)
#   --update        firmware only: keeps settings and history (default: fresh install, erases the board)
#   --dry-run       download, check and detect everything, but do not erase / write
#   --yes           do not ask before erasing
#   --tag vX.Y.Z    release to install (default: latest)
#   --baud N        default 460800
#
# esptool: uses "esptool" / "esptool.py" if installed, else "python3 -m esptool", else downloads the
# standalone esptool from github.com/espressif/esptool. Files are cached in ~/.cache/sedgefield-wind.
set -euo pipefail

REPO="jarrodcorns/weather-station-esp32c6"
BOARD="ESP32-C6"
CHIP="esp32c6"
ESPTOOL_FALLBACK_TAG="v5.7.0"

PORT=""; UPDATE=0; DRY=0; YES=0; TAG="latest"; BAUD=460800; GSM=0

say()  { printf '%s\n' "$*"; }
step() { printf '\n== %s\n' "$*"; }
die()  { printf 'ERROR: %s\n' "$*" >&2; exit 1; }
need_val() { [ $# -ge 2 ] && [ -n "$2" ] || die "$1 needs a value"; }

while [ $# -gt 0 ]; do
  case "$1" in
    --port) need_val "$@"; PORT="$2"; shift 2 ;;
    --update) UPDATE=1; shift ;;
    --dry-run) DRY=1; shift ;;
    --yes|-y) YES=1; shift ;;
    --tag) need_val "$@"; TAG="$2"; shift 2 ;;
    --baud) need_val "$@"; BAUD="$2"; shift 2 ;;
    --gsm) GSM=1; shift ;;
    -h|--help) sed -n '2,20p' "$0" 2>/dev/null || true; exit 0 ;;
    *) die "unknown option $1" ;;
  esac
done
[ "$GSM" = 0 ] || die "there is no GSM build for the ESP32-C6"

plan() {  # prints "offset file" lines
  if [ "$UPDATE" = 1 ]; then echo "0xe000 boot_app0.bin"; echo "0x10000 firmware-esp32c6.bin"; else echo "0x0 full-flash-fresh-install-esp32c6-4MB.bin"; fi
}

CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/sedgefield-wind"
WORK="$CACHE/${REPO//\//_}"
mkdir -p "$WORK"
command -v curl >/dev/null 2>&1 || die "curl is required"

MODE="FRESH INSTALL (erases settings and history)"; [ "$UPDATE" = 1 ] && MODE="firmware UPDATE (keeps settings and history)"
say "Sedgefield Wind installer for the $BOARD ($CHIP) - $MODE"
[ "$DRY" = 1 ] && say "DRY RUN: everything except erasing / writing the board"

step "Downloading the firmware ($TAG release of $REPO)"
BASE="https://github.com/$REPO/releases/latest/download"
[ "$TAG" != latest ] && BASE="https://github.com/$REPO/releases/download/$TAG"
curl -fsSL --retry 3 -o "$WORK/SHA256SUMS.txt" "$BASE/SHA256SUMS.txt" || die "could not download SHA256SUMS.txt from $BASE"
sha() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1; else shasum -a 256 "$1" | cut -d' ' -f1; fi; }
FLASH_ARGS=()
while read -r off file; do
  [ -n "$file" ] || continue
  curl -fsSL --retry 3 -o "$WORK/$file" "$BASE/$file" || die "could not download $file"
  want="$(awk -v f="$file" '{n=$2; sub(/^\*/,"",n); if (n==f) print tolower($1)}' "$WORK/SHA256SUMS.txt" | head -n1)"
  [ -n "$want" ] || die "$file is not listed in SHA256SUMS.txt"
  [ "$(sha "$WORK/$file")" = "$want" ] || die "checksum mismatch for $file (delete $WORK and retry)"
  say "  $file  $(wc -c < "$WORK/$file" | tr -d ' ') bytes  sha256 OK"
  FLASH_ARGS+=("$off" "$WORK/$file")
done < <(plan)

step "Getting esptool"
ESPTOOL=()
if [ -n "${WS_ESPTOOL:-}" ]; then ESPTOOL=("$WS_ESPTOOL")
elif command -v esptool >/dev/null 2>&1; then ESPTOOL=(esptool)
elif command -v esptool.py >/dev/null 2>&1; then ESPTOOL=(esptool.py)
elif python3 -m esptool version >/dev/null 2>&1; then ESPTOOL=(python3 -m esptool)
else
  case "$(uname -s)-$(uname -m)" in
    Linux-x86_64) PLAT=linux-amd64 ;;
    Linux-aarch64|Linux-arm64) PLAT=linux-aarch64 ;;
    Linux-armv7l) PLAT=linux-armv7 ;;
    Darwin-arm64) PLAT=macos-arm64 ;;
    Darwin-x86_64) PLAT=macos-amd64 ;;
    *) die "no esptool found; install it with: pipx install esptool   (or pip install esptool)" ;;
  esac
  EXE="$(find "$CACHE/esptool" -type f -name esptool 2>/dev/null | head -n1 || true)"
  if [ -z "$EXE" ]; then
    ETAG="$(curl -fsSL https://api.github.com/repos/espressif/esptool/releases/latest 2>/dev/null | sed -n 's/.*"tag_name": *"\([^"]*\)".*/\1/p' | head -n1 || true)"
    ETAG="${ETAG:-$ESPTOOL_FALLBACK_TAG}"
    say "Downloading the standalone esptool $ETAG (only the first time)..."
    mkdir -p "$CACHE/esptool"
    curl -fsSL --retry 3 "https://github.com/espressif/esptool/releases/download/$ETAG/esptool-$ETAG-$PLAT.tar.gz" | tar -xz -C "$CACHE/esptool" \
      || die "esptool download failed; install it with: pipx install esptool"
    EXE="$(find "$CACHE/esptool" -type f -name esptool | head -n1)"
    chmod +x "$EXE"
  fi
  ESPTOOL=("$EXE")
fi
VER="$("${ESPTOOL[@]}" version 2>&1 | tail -n1)" || die "esptool does not run: $VER"
say "  esptool $VER"
ERASE=erase_flash; WRITE=write_flash
case "$VER" in v[5-9]*|[5-9].*) ERASE=erase-flash; WRITE=write-flash ;; esac

step "Finding the board"
if [ -z "$PORT" ]; then
  PORTS=()
  for p in /dev/ttyUSB* /dev/ttyACM* /dev/cu.usbserial* /dev/cu.usbmodem* /dev/cu.wchusbserial* /dev/cu.SLAB*; do
    [ -e "$p" ] && PORTS+=("$p")
  done
  if [ "${#PORTS[@]}" -eq 1 ]; then PORT="${PORTS[0]}"; say "Found the board on $PORT"
  elif [ "${#PORTS[@]}" -gt 1 ]; then
    say "Several USB serial ports: ${PORTS[*]}"
    if [ "$DRY" = 1 ]; then PORT="${PORTS[0]}"; say "Dry run: using $PORT"
    else
      printf 'Which one is the %s? Type the full name: ' "$BOARD" > /dev/tty
      read -r PORT < /dev/tty || true
      [ -n "$PORT" ] || die "no port chosen"
    fi
  elif [ "$DRY" = 1 ]; then PORT="/dev/ttyUSB0"; say "Dry run: no USB serial port found; continuing with $PORT"
  else die "no USB serial port found. Plug in the $BOARD with a data USB cable, then run this again (or add --port DEV). Linux: you may need to be in the 'dialout' group."
  fi
fi

COMMON=(--chip "$CHIP" --port "$PORT" --baud "$BAUD")
step "Flashing"
if [ "$UPDATE" = 0 ] && [ "$DRY" = 0 ] && [ "$YES" = 0 ]; then
  say "This ERASES the $BOARD on $PORT, including saved settings and history."
  say "To update a running station use --update instead."
  printf 'Type YES to continue: ' > /dev/tty
  ans=""; read -r ans < /dev/tty || true
  [ "$ans" = YES ] || { say "Cancelled, nothing was written."; exit 0; }
fi
if [ "$DRY" = 1 ]; then
  [ "$UPDATE" = 0 ] && say "  would run: esptool ${COMMON[*]} $ERASE"
  say "  would run: esptool ${COMMON[*]} $WRITE ${FLASH_ARGS[*]}"
  say "Dry run finished: downloads, checksums, esptool and port detection all OK."
  exit 0
fi
if [ "$UPDATE" = 0 ]; then
  say "Erasing the flash (about 10-20 s)..."
  "${ESPTOOL[@]}" "${COMMON[@]}" "$ERASE" || die "erase failed (check the cable / port, or hold BOOT while it connects)"
fi
say "Writing and verifying..."
"${ESPTOOL[@]}" "${COMMON[@]}" "$WRITE" "${FLASH_ARGS[@]}" || die "write failed (check the cable / port, or hold BOOT while it connects)"
say "Written and verified (esptool checked the flash hash)."

step "Done - next steps"
if [ "$UPDATE" = 1 ]; then
  say "The station restarts with the new firmware; settings and history are kept."
else
  say "1. Join the Wi-Fi hotspot  Sedgefield-Wind  (password  changeme123 )."
  say "2. Open  http://192.168.4.1  (the sign-in page may pop up by itself)."
  say "3. Admin sign in with  changeme123 , then change the admin and hotspot passwords in Settings."
fi
say ""
say "Wiring (ESP32-C6): WR-01 TX -> GPIO20, RX -> GPIO19, ALM -> GPIO18 (optional), GND -> GND."
say "Never put 12 V or 19 V on the board's 5V/Vin pin: a higher-voltage supply goes ONLY to WR-01 V+."
