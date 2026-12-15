# PlatformIO pre-script: gzip every file in web/ into data/www/*.gz so the
# LittleFS image is small and pages load fast over the hotspot.
import gzip, os, shutil
try:
    Import("env")  # noqa: F821
    root = env.subst("$PROJECT_DIR")  # noqa: F821
except Exception:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# rebuild the single-file offline viewer first (web/viewer.htm)
import subprocess, sys
subprocess.run([sys.executable, os.path.join(root, "tools", "build_viewer.py")], check=True)
src = os.path.join(root, "web")
dst = os.path.join(root, "data", "www")
if os.path.isdir(dst):
    shutil.rmtree(dst)
os.makedirs(dst, exist_ok=True)
total = 0
for name in sorted(os.listdir(src)):
    p = os.path.join(src, name)
    if not os.path.isfile(p):
        continue
    with open(p, "rb") as f:
        raw = f.read()
    out = os.path.join(dst, name + ".gz")
    with gzip.GzipFile(out, "wb", compresslevel=9, mtime=0) as g:
        g.write(raw)
    total += os.path.getsize(out)
print("gzip_web: %d web files -> data/www (%d bytes gz)" % (len(os.listdir(dst)), total))

# Embed the same gzipped files in firmware (src/web_assets.cpp) so a firmware-only
# flash at 0x0 updates the UI without rewriting LittleFS (history stays intact).
MIME = {
    ".htm": "text/html", ".html": "text/html",
    ".js": "application/javascript", ".css": "text/css",
    ".svg": "image/svg+xml", ".json": "application/json",
    ".png": "image/png", ".ico": "image/x-icon",
}
def _sym(name):
    return "ASSET_" + "".join(ch if ch.isalnum() else "_" for ch in name)
h_path = os.path.join(root, "src", "web_assets.h")
c_path = os.path.join(root, "src", "web_assets.cpp")
assets = []
for name in sorted(os.listdir(dst)):
    if not name.endswith(".gz"):
        continue
    raw_name = name[:-3]
    ext = os.path.splitext(raw_name)[1].lower()
    mime = MIME.get(ext, "application/octet-stream")
    data = open(os.path.join(dst, name), "rb").read()
    assets.append((raw_name, mime, _sym(raw_name), data))
with open(h_path, "w") as h:
    h.write("#pragma once\n#include <Arduino.h>\n\n")
    h.write("struct WebAsset {\n  const char* path;\n  const char* mime;\n  const uint8_t* data;\n  size_t len;\n};\n")
    h.write("const WebAsset* findWebAsset(const char* path);\n")
with open(c_path, "w") as c:
    c.write('#include "web_assets.h"\n#include <string.h>\n\n')
    for path, mime, sym, data in assets:
        c.write("static const uint8_t %s[] PROGMEM = {\n" % sym)
        for i in range(0, len(data), 16):
            chunk = data[i:i+16]
            c.write("  " + ", ".join("0x%02X" % b for b in chunk) + ",\n")
        c.write("};\n")
        c.write("static const size_t %s_LEN = %d;\n\n" % (sym, len(data)))
    c.write("static const WebAsset WEB_ASSETS[] = {\n")
    for path, mime, sym, data in assets:
        c.write('  {"%s", "%s", %s, %s_LEN},\n' % (path, mime, sym, sym))
    c.write("};\n")
    c.write("static const size_t WEB_ASSET_COUNT = %d;\n\n" % len(assets))
    c.write("const WebAsset* findWebAsset(const char* path) {\n")
    c.write("  if (!path) return nullptr;\n")
    c.write("  if (path[0] == '/') path++;\n")
    c.write("  for (size_t i = 0; i < WEB_ASSET_COUNT; i++)\n")
    c.write("    if (!strcmp(path, WEB_ASSETS[i].path)) return &WEB_ASSETS[i];\n")
    c.write("  return nullptr;\n}\n")
print("embed_web: %d assets -> src/web_assets.cpp (%d bytes gz)" % (len(assets), sum(len(a[3]) for a in assets)))


# Pack at most the GSM firmware into LittleFS. History rings already use ~603 KB of the
# ~2 MB filesystem; a second 560 KB image would leave too little margin for wear and wx cache.
import hashlib, json, re
def _fw_version():
    t = open(os.path.join(root, "platformio.ini")).read()
    m = re.search(r'FW_VERSION=\\"([^\\"]+)', t)
    return m.group(1) if m else "0"
def _find_bin(env, fallback):
    a = os.path.join(root, ".pio", "build", env, "firmware.bin")
    b = os.path.join(root, "release", fallback)
    return a if os.path.isfile(a) else (b if os.path.isfile(b) else None)
fw_dir = os.path.join(root, "data", "firmware")
if os.path.isdir(fw_dir):
    shutil.rmtree(fw_dir)
os.makedirs(fw_dir, exist_ok=True)
files = []
gsm = _find_bin("nodemcu_gsm", "firmware-gsm.bin")
wifi = _find_bin("nodemcu", "firmware-wifi.bin")
if gsm:
    dest = os.path.join(fw_dir, "firmware-gsm.bin")
    shutil.copy2(gsm, dest)
    raw = open(dest, "rb").read()
    files.append({"name": "firmware-gsm.bin", "path": "/firmware/firmware-gsm.bin",
                  "label": "Wi-Fi + GSM (A7670E / SIM7600)",
                  "note": "Flash this after wiring the LTE modem. OTA via /update is the easiest path.",
                  "size": len(raw), "sha256": hashlib.sha256(raw).hexdigest(), "onDevice": True})
if wifi:
    raw = open(wifi, "rb").read()
    files.append({"name": "firmware-wifi.bin", "path": "/firmware/firmware-wifi.bin",
                  "label": "Wi-Fi only",
                  "note": "Not stored on the station: 14 days of history already uses ~600 KB of the 2 MB filesystem, so only the GSM image (~560 KB) is kept here. Flash from a PC with the copy in release/, or pio run -e nodemcu.",
                  "size": len(raw), "sha256": hashlib.sha256(raw).hexdigest(), "onDevice": False})
man = {"version": _fw_version(), "files": files}
open(os.path.join(fw_dir, "manifest.json"), "w").write(json.dumps(man, indent=2))
print("firmware pack: v%s  %s" % (man["version"], [(f["name"], f["size"], "on-device" if f["onDevice"] else "listed-only") for f in files]))
