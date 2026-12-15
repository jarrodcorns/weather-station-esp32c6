#!/usr/bin/env bash
# Build the ESP32-C3 / ESP32-C6 firmware and lay out the release assets.
#   tools/package_esp32.sh esp32c3 /path/to/release-assets
# Needs PlatformIO (pio) and esptool >= 4.7 (pip install esptool) on PATH, or set PIO= / ESPTOOL=.
set -euo pipefail
ENV="${1:?usage: package_esp32.sh esp32c3|esp32c6 OUTDIR}"
OUT="${2:?usage: package_esp32.sh esp32c3|esp32c6 OUTDIR}"
PIO="${PIO:-pio}"
ESPTOOL="${ESPTOOL:-esptool}"
cd "$(dirname "$0")/.."
case "$ENV" in
  esp32c3) CHIP=esp32c3; NAME="ESP32-C3" ;;
  esp32c6) CHIP=esp32c6; NAME="ESP32-C6" ;;
  *) echo "unknown env $ENV" >&2; exit 1 ;;
esac
VER=$(sed -n 's/.*-DFW_VERSION=\\"\([0-9.]*\)\\".*/\1/p' platformio.ini | tail -1)
"$PIO" run -e "$ENV"
B=".pio/build/$ENV"
BOOTAPP0=$(find "$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions" -name boot_app0.bin | head -1)
mkdir -p "$OUT"
cp "$B/firmware.bin" "$OUT/firmware-$ENV.bin"
cp "$BOOTAPP0" "$OUT/boot_app0.bin"
# Whole 4 MB flash: bootloader 0x0, partition table 0x8000, OTA data 0xe000, app 0x10000.
# Everything else (NVS settings at 0x9000, LittleFS history at 0x350000) is left erased (0xFF):
# the firmware formats LittleFS on its first boot and starts with default settings.
"$ESPTOOL" --chip "$CHIP" merge-bin -o "$OUT/full-flash-fresh-install-$ENV-4MB.bin" \
  --flash-mode dio --flash-freq 80m --flash-size 4MB --pad-to-size 4MB \
  0x0 "$B/bootloader.bin" 0x8000 "$B/partitions.bin" 0xe000 "$BOOTAPP0" 0x10000 "$B/firmware.bin"
cat > "$OUT/manifest-$ENV.json" <<EOF
{
  "name": "Sedgefield Wind ($NAME, Wi-Fi)",
  "version": "$VER",
  "new_install_prompt_erase": true,
  "builds": [
    {
      "chipFamily": "$NAME",
      "parts": [
        { "path": "full-flash-fresh-install-$ENV-4MB.bin", "offset": 0 }
      ]
    }
  ]
}
EOF
echo "packaged $ENV v$VER into $OUT"
