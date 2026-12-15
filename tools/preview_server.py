#!/usr/bin/env python3
"""Preview mode: serves web/ and simulates the ESP8266 REST API with realistic
synthetic Sedgefield wind/rain data, so the dashboard can be tried on a PC.
    python tools/preview_server.py [port]     -> http://localhost:8080
"""
import os, json, math, os, random, sys, time, csv, io
from http.server import ThreadingHTTPServer, SimpleHTTPRequestHandler
from urllib.parse import urlparse, parse_qs

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "web")
TZ = 7200
CFG = {"siteName": "Sedgefield - Cloud 9", "lat": -34.0060, "lon": 22.7939, "elevation": 138, "launchHeading": 245,
       "vaneOffset": 0, "declination": -29.2, "tzOffsetMin": 120, "units": "kmh", "flyMin": 12, "flyMax": 30,
       "flyGustMax": 35, "flyGustSpread": 12, "dirMin": 113, "dirMax": 247, "apSsid": "Sedgefield-Wind", "apChannel": 6,
       "hostname": "weather", "captive": True, "staSsid": "Phone-Hotspot", "wrMode": "auto", "wrBaud": 115200, "wrAutoBaud": True,
       "mbAddr": 1, "speedFactor": 1.0, "rainPerTip": 0.2794, "alertOn": True, "alertWind": 30, "alertGust": 38, "alertRain": 2, "wxEnabled": True, "wxIntervalMin": 30, "upEnabled": False, "upUrl": "", "upIntervalSec": 300,
       "gsmEnabled": True, "apn": "internet", "apnUser": "", "gsmBaud": 38400, "fw": "1.2.9", "wifiMode": "both", "cfgVer": 4, "logIntervalMin": 1, "flyAvgMin": 20, "accent": "cyan", "gsmBuild": True}
CFG.update({"nOn": True, "ntfyUrl": "https://ntfy.sh", "ntfyTopic": "my-wind-station-topic", "tgChat": "", "tgSet": False,
            "nAdmin": True, "nGust": True, "nFly": True, "nWind": True, "nGustKmh": 40, "nFlyTimes": "07:00, 12:30",
            "nWindMin": 15, "nWindMax": 28, "nDirFrom": 200, "nDirTo": 250, "nWindWin": 15, "nWindSd": 4, "nWindSpread": 12, "nCoolMin": 120})
random.seed(7)
LOCK = {"fails": 0, "until": 0.0}   # mirrors the firmware: 5 wrong -> 30 min
NOTE = {"seq": 0, "last": {"seq": 0, "ok": False, "ntfy": 0, "tg": 0, "at": 0, "err": ""}}
def _locked(): 
    if LOCK["until"] and time.time() >= LOCK["until"]: LOCK.update(fails=0, until=0.0)
    return LOCK["until"] > 0
def _lock_json(err):
    lk = _locked()
    return {"error": err, "locked": lk, "retrySec": int(max(0, LOCK["until"] - time.time()) + 0.999) if lk else 0, "left": 0 if lk else 5 - LOCK["fails"]}
def _fail():
    if _locked(): return
    LOCK["fails"] += 1
    if LOCK["fails"] >= 5: LOCK["until"] = time.time() + 1800
ADMIN_PASS = "changeme123"
TOKENS = {}  # token -> last activity epoch
PUBLIC_CFG = {"siteName","lat","lon","elevation","launchHeading","vaneOffset","declination","tzOffsetMin",
              "units","accent","speedFactor","rainPerTip","alertOn","alertWind","alertGust","alertRain",
              "flyMin","flyMax","flyGustMax","flyGustSpread","flyAvgMin","dirMin","dirMax","wxEnabled","hostname","fw","cfgVer","gsmBuild","wifiMode"}

def _public_cfg():
    return {k: CFG[k] for k in PUBLIC_CFG if k in CFG}

def _auth_value(handler, body=None):
    h = handler.headers.get("X-Auth") or ""
    if h: return h
    q = parse_qs(urlparse(handler.path).query)
    if q.get("auth"): return q["auth"][0]
    if isinstance(body, dict):
        return body.get("token") or body.get("auth") or body.get("password") or ""
    return ""

def _token_ok(tok, touch=True):
    if not tok or tok not in TOKENS: return False
    if time.time() - TOKENS[tok] > 1800: TOKENS.pop(tok, None); return False
    if touch: TOKENS[tok] = time.time()
    return True

def _is_admin(handler, body=None):
    a = _auth_value(handler, body)
    if _token_ok(a): return True
    if not a or _locked(): return False
    if a == ADMIN_PASS: LOCK["fails"] = 0; return True
    if not (len(a) == 16 and all(c in "0123456789abcdef" for c in a)): _fail()
    return False

START = time.time()
RAIN = {"tips": 3, "seq": 3, "lastTip": int(time.time()) - 12, "extra": 0.8382}

WX = {}
STA = {"state": "connected", "ip": "192.168.43.18", "rssi": -54, "gw": "192.168.43.1", "inet": True, "err": ""}
SCAN = {"state": "idle", "t": 0}
SCAN_NETS = [
    {"ssid": "Phone-Hotspot", "rssi": -48, "ch": 6, "enc": True, "hidden": False},
    {"ssid": "TN-Fibre-2G", "rssi": -62, "ch": 1, "enc": True, "hidden": False},
    {"ssid": "Guest-Cafe", "rssi": -76, "ch": 11, "enc": True, "hidden": False},
    {"ssid": "Open-Workshop", "rssi": -81, "ch": 3, "enc": False, "hidden": False},
    {"ssid": "HiddenNet", "rssi": -88, "ch": 8, "enc": True, "hidden": True},
]
def wind_at(t):
    """Synthetic coastal regime: morning NW land breeze, afternoon SW sea breeze, frontal days."""
    lh = ((t + TZ) % 86400) / 3600.0
    day = (t + TZ) // 86400
    syn = 0.5 + 0.5 * math.sin(day * 1.3)                    # synoptic strength 0..1
    sea = max(0.0, math.sin((lh - 9.5) / 9.0 * math.pi))     # sea breeze 09:30-18:30
    base = 1.5 + 5.5 * sea * (0.6 + 0.6 * syn) + 1.2 * syn
    turb = 0.9 * math.sin(t / 97.0) + 0.6 * math.sin(t / 31.0 + day) + 0.4 * math.sin(t / 13.0)
    s = max(0.0, base + turb * (0.4 + 0.25 * base / 4))
    d = 320 - 108 * sea + 25 * math.sin(t / 1800.0 + day) + 8 * math.sin(t / 60.0)
    return s, d % 360

def rain_at(t):
    day = (t + TZ) // 86400
    lh = ((t + TZ) % 86400) / 3600.0
    if day % 5 in (1, 2) and 2 < lh < 9:
        return 0.2794 * max(0, round(1.4 * math.sin((lh - 2) / 7 * math.pi) + 0.3 * math.sin(t / 300.0)))
    return 0.0

def minute_rec(m):
    t = m * 60
    sp = [wind_at(t + k)[0] for k in range(0, 60, 6)]
    d = wind_at(t + 30)[1]
    r = dict(t=t, s=sum(sp) / len(sp), g=max(sp) * 1.12, l=min(sp) * 0.9, d=round(d), r=rain_at(t), sd=8 + 6 * random.random())
    if os.environ.get("PREVIEW_JUNK"):          # stored garbage like the real board had: 144 km/h gusts, 50 m/s averages
        if m % 97 == 0: r["g"] = 40.0
        if m % 211 == 0: r["s"] = 50.0
    return r

def history(frm, to, pts):
    span = max(60, to - frm)
    res = 3600 if span > 14 * 86400 else 60
    step = max(res, ((span // res + pts - 1) // pts) * res)
    rows = []
    b = int(frm // step) * step
    while b <= to:
        n = max(1, step // 60)
        sub = [minute_rec(int(b // 60) + k * max(1, n // 12)) for k in range(min(n, 12))]
        for r in sub:                            # same read-time sanitising as storeStreamHistory(): junk gust clamped, junk average dropped
            if r["s"] > 120 / 3.6: r["s"] = None
            elif r["g"] > 150 / 3.6 or r["g"] > r["s"] * 4 + 30 / 3.6: r["g"] = r["s"]
        sub = [r for r in sub if r["s"] is not None] or sub[:1]
        sx = sum(math.sin(math.radians(r["d"])) for r in sub); sy = sum(math.cos(math.radians(r["d"])) for r in sub)
        rain = sum(r["r"] for r in sub) * (n / len(sub))
        rows.append([b, round(sum(r["s"] for r in sub) / len(sub), 2), round(max(r["g"] for r in sub), 2),
                     round(min(r["l"] for r in sub), 2), int(math.degrees(math.atan2(sx, sy)) % 360), round(rain, 2),
                     round(sum(r["sd"] for r in sub) / len(sub))])
        b += step
    return dict(frm=frm, to=to, step=step, res=res, rows=rows)

def do_tip():
    tip = CFG.get("rainPerTip") or 0.2794
    RAIN["tips"] += 1
    RAIN["seq"] += 1
    RAIN["lastTip"] = int(time.time())
    RAIN["extra"] += tip

def live():
    t = int(time.time())
    s, d = wind_at(t)
    W = CFG.get("flyAvgMin") or 20
    if W not in (5, 10, 15, 20, 30): W = 20
    mW = [minute_rec(t // 60 - k) for k in range(W)]
    mPrev = [minute_rec(t // 60 - k) for k in range(W, 2 * W)]
    m30 = [minute_rec(t // 60 - k) for k in range(30)]
    a10 = sum(r["s"] for r in mW) / W; g10 = max(r["g"] for r in mW); l10 = min(r["l"] for r in mW)
    xs = list(range(30)); ys = [r["s"] for r in reversed(m30)]
    mx = sum(xs) / 30; my = sum(ys) / 30
    slope = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sum((x - mx) ** 2 for x in xs) * 10
    def md(rs):
        sx = sum(math.sin(math.radians(r["d"])) for r in rs); sy = sum(math.cos(math.radians(r["d"])) for r in rs)
        return math.degrees(math.atan2(sx, sy)) % 360
    d10 = md(mW); dchg = (d10 - md(mPrev) + 540) % 360 - 180
    a, g, l = a10 * 3.6, g10 * 3.6, l10 * 3.6
    why, score = [], 2
    inwin = CFG["dirMin"] <= d10 <= CFG["dirMax"]
    if not inwin: score = 0; why.append("direction %d\u00b0 outside window %d-%d" % (d10, CFG["dirMin"], CFG["dirMax"]))
    if a < CFG["flyMin"]: score = 0 if a < CFG["flyMin"] * .75 else min(score, 1); why.append("too light" if a < CFG["flyMin"] * .75 else "light")
    if a > CFG["flyMax"]: score = 0; why.append("too strong")
    if g > CFG["flyGustMax"]: score = 0; why.append("gusts too strong")
    if g - l > CFG["flyGustSpread"]: score = 0; why.append("gust spread %.0f km/h" % (g - l))
    elif g - l > CFG["flyGustSpread"] * .8: score = min(score, 1); why.append("turbulent")
    day0 = ((t + TZ) // 86400) * 86400 - TZ
    today = sum(rain_at(x) for x in range(int(day0), t, 60))
    h24 = sum(rain_at(x) for x in range(t - 86400, t, 60))
    h1 = sum(rain_at(x) for x in range(t - 3600, t, 60))
    return {"t": t, "tv": True, "ts": "browser", "up": int(time.time() - START) + 52000, "ok": True, "age": 0, "src": "json",
            "baud": 115200, "frames": int(time.time() - START) + 52000, "bad": 3,
            "w": {"s": round(s, 2), "d": round(d), "draw": round(d), "s2": round(a10 * .98, 2), "d2": round(d10), "g2": round(g10 * .9, 2),
                  "s10": round(a10, 2), "d10": round(d10), "g10": round(g10, 2), "gc": round(max(s, g10 * .85), 2)},
            "r": (lambda tip, extra, lastTip, age: {
                    "h1": round(extra, 2), "h24": round(extra, 2), "tot": round(extra, 2),
                    "today": round(extra, 2),
                    "rate": round((extra / 600.0 * 3600.0) * (max(0, 1 - age / 600.0) if age < 600 else 0), 2),
                    "d7": round(extra, 1), "d30": round(extra, 1),
                    "last": 0 if age < 60 else int(age / 60),
                    "tips": RAIN["tips"], "seq": RAIN["seq"], "lastTip": lastTip, "tipMm": tip
                })(CFG.get("rainPerTip") or 0.2794, RAIN["extra"], RAIN["lastTip"] or t, max(0, t - (RAIN["lastTip"] or t))),
            "tr": {"slope": round(slope, 2), "dchg": round(dchg, 1), "gf": round(g10 / max(.3, a10), 2), "sd": 14, "a10": round(a10, 2),
                   "g10": round(g10, 2), "l10": round(l10, 2), "d10": round(d10), "win": W, "fly": score, "why": "; ".join(why) or "within limits"},
            "alm": False, "net": {"sta": STA["state"] == "connected", "staState": STA["state"], "staSsid": CFG.get("staSsid") or "",
                                  "ip": STA["ip"] if STA["state"] == "connected" else "", "rssi": STA["rssi"] if STA["state"] == "connected" else 0,
                                  "gw": STA["gw"] if STA["state"] == "connected" else "", "inet": STA["inet"] if STA["state"] == "connected" else False,
                                  "staErr": STA["err"], "apIp": "192.168.4.1", "apSsid": CFG["apSsid"], "ch": 6, "mdns": "weather.local",
                                  "clients": 2, "gsm": True, "reg": True, "data": True, "csq": 19,
                                  "op": "Vodacom", "gip": "10.48.7.2", "ginfo": "A7670E", "wx": t - 900, "wxErr": "", "upLast": t - 120,
                                  "upCode": 200, "upN": 311,
                                  "wifiMode": CFG.get("wifiMode") or "both", "apUp": excl() in ("ap", "searching"), "excl": excl(),
                                  "apFallback": excl() == "searching", "apFallbackMsg": "Own hotspot on, looking for " + (CFG.get("staSsid") or "") + " - it switches off by itself once the phone hotspot connects",
                                  "staReconnects": STA.get("reconnects", 2),
                                  "staDiscReason": STA.get("discReason", 200),
                                  "staDiscReasonTxt": STA.get("discReasonTxt") or "beacon timeout (200)"}, "heap": 22816}

def excl():
    mode = CFG.get("wifiMode") or "both"
    if mode == "ap" or not CFG.get("staSsid"): return "ap"
    return "sta" if STA["state"] == "connected" else "searching"

def hist():
    now = int(time.time())
    return {"recBytes": 16, "intMin": 1, "minSlots": 20160, "minBytes": 322560, "minDays": 14, "hrSlots": 17544, "hrBytes": 280704,
            "hrDays": 731, "flushMin": 10, "pending": 4, "oldestMin": now - 5 * 86400 - 3600, "oldestHr": now - 41 * 86400,
            "minFull": False, "hrFull": False, "minFullAt": now + 9 * 86400 - 3600, "hrFullAt": now + 690 * 86400}

def disc():
    now = int(time.time())
    return [{"up": 52000, "t": now - 1500, "r": 200, "txt": "beacon timeout", "rssi": -71, "dur": 1260},
            {"up": 50400, "t": now - 4100, "r": 2, "txt": "auth expire", "rssi": -69, "dur": 3300},
            {"up": 46000, "t": now - 9000, "r": 15, "txt": "4-way handshake timeout", "rssi": -73, "dur": 540}]

def forecast():
    t0 = (int(time.time()) // 3600) * 3600
    hours = [t0 + 3600 * i for i in range(24)]
    iso = lambda t: time.strftime("%Y-%m-%dT%H:%M", time.gmtime(t + TZ))
    hs = [wind_at(t) for t in hours]
    return {"latitude": CFG["lat"], "longitude": CFG["lon"],
            "current": {"temperature_2m": 21.4, "relative_humidity_2m": 68, "wind_speed_10m": round(hs[0][0], 1), "wind_direction_10m": round(hs[0][1]),
                        "wind_gusts_10m": round(hs[0][0] * 1.5, 1), "weather_code": 2, "pressure_msl": 1016.2, "cloud_cover": 35},
            "hourly": {"time": [iso(t) for t in hours], "temperature_2m": [round(17 + 6 * math.sin(((t + TZ) % 86400 / 3600 - 8) / 12 * math.pi), 1) for t in hours],
                       "wind_speed_10m": [round(h[0] * 1.05, 1) for h in hs], "wind_direction_10m": [round(h[1]) for h in hs],
                       "wind_gusts_10m": [round(h[0] * 1.55, 1) for h in hs], "precipitation_probability": [int(max(0, 60 * math.sin(i / 5))) if i > 12 else 5 for i in range(24)],
                       "precipitation": [0.0] * 24, "weather_code": [2] * 24},
            "daily": {"sunrise": [iso(t0)[:11] + "05:12"], "sunset": [iso(t0)[:11] + "19:28"]}}

class H(SimpleHTTPRequestHandler):
    def __init__(self, *a, **k):
        super().__init__(*a, directory=ROOT, **k)
    def log_message(self, *a): pass
    def js(self, obj, code=200):
        b = json.dumps(obj).encode()
        self.send_response(code); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(b)))
        self.send_header("X-Fetched", str(int(time.time()) - 900)); self.end_headers(); self.wfile.write(b)
    def deny(self):
        return self.js({"error": "admin password required"}, 401)
    def do_GET(self):
        u = urlparse(self.path); q = {k: v[0] for k, v in parse_qs(u.query).items()}
        if u.path == "/firmware/manifest.json" or u.path.startswith("/firmware/"):
            if not _is_admin(self): return self.deny()
            root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
            rel = u.path.split("/firmware/", 1)[-1] or "manifest.json"
            for base in (os.path.join(root, "data", "firmware"), os.path.join(root, "release")):
                path = os.path.join(base, rel)
                if os.path.isfile(path):
                    data = open(path, "rb").read(); typ = "application/json" if rel.endswith(".json") else "application/octet-stream"
                    self.send_response(200); self.send_header("Content-Type", typ); self.send_header("Content-Length", str(len(data)))
                    if typ.endswith("octet-stream"): self.send_header("Content-Disposition", 'attachment; filename="%s"' % os.path.basename(path))
                    self.end_headers(); self.wfile.write(data); return
            self.send_response(404); self.end_headers(); return
        if u.path == "/": self.path = "/index.htm"; return super().do_GET()
        if u.path == "/api/stream":
            self.send_response(200); self.send_header("Content-Type", "text/event-stream"); self.send_header("Cache-Control", "no-store"); self.end_headers()
            try:
                while True:
                    self.wfile.write(("data: " + json.dumps(live()) + "\n\n").encode()); self.wfile.flush(); time.sleep(1)
            except Exception: return
        if u.path == "/api/live": return self.js(live())
        if u.path == "/api/config":
            admin = _is_admin(self)
            if q.get("backup") == "1":
                if not admin: return self.deny()
                return self.js(dict(CFG, adminPass=ADMIN_PASS))
            return self.js(CFG if admin else _public_cfg())
        if u.path == "/api/authstate": return self.js(_lock_json(""))
        if u.path == "/api/ota":
            if not _is_admin(self): return self.deny()
            return self.js({"sketch": 748416, "free": 1347584, "max": 1343488, "md5": "9bcec9b10950af4519da919873088ba8", "flash": 4194304, "fs": 2072576, "arduinoOta": True, "host": CFG["hostname"], "fw": CFG["fw"]})
        if u.path == "/api/notify/status":
            if not _is_admin(self): return self.deny()
            L = NOTE["last"]
            if NOTE["seq"] and L["seq"] != NOTE["seq"] and time.time() - NOTE.get("t", 0) > 1.5:
                NOTE["last"] = {"seq": NOTE["seq"], "ok": True, "ntfy": 200, "tg": 0, "at": int(time.time()), "err": ""}
            return self.js({"on": CFG["nOn"], "ntfy": bool(CFG.get("ntfyTopic")), "tg": False, "queued": 0, "sent": 1, "dropped": 0, "online": True, "timeOk": True, "heap": 18400, "last": NOTE["last"]})
        if u.path == "/api/session":
            if not _is_admin(self): return self.deny()
            a = _auth_value(self)
            rem = 1800
            if a in TOKENS: rem = max(0, int(1800 - (time.time() - TOKENS[a])))
            return self.js({"ok": True, "idleSec": 1800, "remainSec": rem})
        if u.path == "/api/_mock":
            q = parse_qs(u.query)
            if q.get("state"): STA["state"] = q["state"][0]
            if q.get("tip"): do_tip()
            return self.js({"ok": True, "excl": excl(), "rain": {"tips": RAIN["tips"], "seq": RAIN["seq"], "lastTip": RAIN["lastTip"]}})
        if u.path == "/api/storage":
            if not _is_admin(self): return self.deny()
            return self.js({"total": 2072576, "used": 1376256, "minuteDays": 14, "hourDays": 731, "hist": hist()})
        if u.path == "/api/weather":
            if WX.get("d"): body = WX["d"]; f = WX["t"]
            elif os.environ.get("NOWX"): self.send_response(404); self.end_headers(); return
            else: body = json.dumps(forecast()).encode(); f = int(time.time()) - 2400
            self.send_response(200); self.send_header("Content-Type", "application/json"); self.send_header("X-Fetched", str(f))
            self.send_header("Access-Control-Expose-Headers", "X-Fetched"); self.end_headers(); self.wfile.write(body); return
        if u.path == "/api/status":
            if not _is_admin(self): return self.deny()
            t = int(time.time())
            return self.js({"fw": CFG["fw"], "wifiMode": CFG.get("wifiMode") or "both", "apUp": excl() in ("ap", "searching"), "excl": excl(), "hist": hist(), "disc": disc(), "kaMiss": 0, "resetInfo": "", "staReconnects": STA.get("reconnects", 2), "staDiscReason": 200, "staDiscReasonTxt": "beacon timeout (200)", "built": "Dec  3 2026 12:40:00", "gsmBuild": True, "up": t - int(START) + 52000, "reset": "Power On",
                            "heap": 23816, "maxBlock": 15200, "frag": 9, "chip": "a4c1e2", "flash": 4194304, "sketch": 559191, "sketchFree": 1531904, "cpu": 80,
                            "fsTotal": 2072576, "fsUsed": 1376256, "apSsid": CFG["apSsid"], "apIp": "192.168.4.1", "clients": 2, "ch": 6, "mac": "A6:CF:12:3B:9E:01",
                            "sta": STA["state"] == "connected", "staSsid": CFG.get("staSsid") or "", "staIp": STA["ip"] if STA["state"] == "connected" else "",
                            "rssi": STA["rssi"] if STA["state"] == "connected" else 0, "staState": STA["state"], "gw": STA["gw"] if STA["state"] == "connected" else "",
                            "inet": STA["inet"] if STA["state"] == "connected" else False, "staErr": STA["err"], "mdns": "weather.local",
                            "gsm": True, "gsmReg": True, "gsmData": True, "csq": 19, "op": "Vodacom",
                            "ginfo": "A7670E-LASE", "t": t, "tv": True, "ts": "browser", "link": True, "age": 0, "src": "J", "baud": 115200,
                            "frames": t - int(START) + 52000, "bad": 3, "vaneFault": False, "alm": False, "minutesInRam": 60})
        if u.path in ("/api/history", "/api/history.csv"):
            if u.path.endswith(".csv") or q.get("download") == "1":
                if not _is_admin(self): return self.deny()
            to = int(q.get("to", time.time())); r = q.get("range", "24h")
            mult = {"m": 60, "h": 3600, "d": 86400, "y": 31536000}.get(r[-1], 1)
            frm = int(q.get("from", to - int(r[:-1]) * mult if r[-1] in "mhdy" else to - int(r)))
            if q.get("res") == "hour" and to - frm <= 14 * 86400: frm = frm - 0  # preview: hourly handled by span below
            hdat = history(frm, to, int(q.get("points", 30000 if q.get("download") == "1" or u.path.endswith(".csv") else 720)))
            if u.path.endswith(".csv"):
                out = io.StringIO(); w = csv.writer(out); w.writerow(["time_local", "epoch_utc", "wind_avg_kmh", "gust_kmh", "lull_kmh", "dir_deg_true", "dir_sd_deg", "rain_mm"])
                for row in hdat["rows"]:
                    w.writerow([time.strftime("%Y-%m-%d %H:%M", time.gmtime(row[0] + TZ)), row[0], round(row[1] * 3.6, 1), round(row[2] * 3.6, 1), round(row[3] * 3.6, 1), row[4], row[6], row[5]])
                b = out.getvalue().encode(); self.send_response(200); self.send_header("Content-Type", "text/csv")
                self.send_header("Content-Disposition", 'attachment; filename="wind-history.csv"'); self.end_headers(); self.wfile.write(b); return
            return self.js({"format": "sedgefield-wind-v1", "units": "m/s,mm,deg", "from": hdat["frm"], "to": hdat["to"], "step": hdat["step"], "res": hdat["res"], "cols": ["t", "s", "g", "l", "d", "r", "sd"], "rows": hdat["rows"]})
        if u.path == "/api/wifi/scan":
            if not _is_admin(self): return self.deny()
            refresh = q.get("refresh", "0") == "1" or SCAN["state"] == "idle"
            if refresh:
                SCAN["state"] = "scanning"; SCAN["t"] = time.time()
                return self.js({"state": "scanning", "note": "ESP8266 is 2.4 GHz only; 5 GHz networks will not appear."})
            if SCAN["state"] == "scanning" and time.time() - SCAN["t"] < 0.35:
                return self.js({"state": "scanning", "note": "ESP8266 is 2.4 GHz only; 5 GHz networks will not appear."})
            SCAN["state"] = "done"
            return self.js({"state": "done", "note": "ESP8266 is 2.4 GHz only; 5 GHz networks will not appear.", "networks": SCAN_NETS})
        return super().do_GET()

    def do_POST(self):
        n = int(self.headers.get("Content-Length", 0)); raw = self.rfile.read(n) if n else b"{}"; body = raw.decode("utf-8", "ignore")
        u = urlparse(self.path)
        try: bj = json.loads(body) if body else {}
        except Exception: bj = {}
        if u.path == "/api/login":
            if _locked(): return self.js(_lock_json("admin sign-in locked"), 429)
            pw = bj.get("password") or bj.get("auth") or ""
            if pw == ADMIN_PASS:
                LOCK["fails"] = 0
                tok = "%016x" % random.getrandbits(64)
                TOKENS[tok] = time.time()
                return self.js({"ok": True, "token": tok, "idleSec": 1800})
            if pw: _fail()
            return self.js(_lock_json("admin sign-in locked" if _locked() else "wrong password"), 429 if _locked() else 401)
        if u.path == "/update":
            if not _is_admin(self): return self.js(_lock_json("admin password required"), 401)
            return self.js({"ok": True, "bytes": n, "md5": parse_qs(u.query).get("md5", [""])[0]})
        if u.path == "/api/notify/test":
            if not _is_admin(self, bj): return self.deny()
            if not CFG.get("ntfyTopic"): return self.js({"error": "Set an ntfy topic or a Telegram bot token and chat id first (and Save)."}, 400)
            NOTE["seq"] += 1; NOTE["t"] = time.time()
            return self.js({"ok": True, "seq": NOTE["seq"]})
        if u.path == "/api/logout":
            a = _auth_value(self, bj)
            TOKENS.pop(a, None)
            return self.js({"ok": True})
        if u.path == "/api/weather":
            WX["d"] = body.encode(); WX["t"] = int(time.time()); return self.js({"ok": True})
        # Automatic clock sync stays public; force + every other write needs auth.
        if u.path == "/api/time" and not bj.get("force"):
            return self.js({"used": True})
        need = u.path in ("/api/config", "/api/restart", "/api/reboot", "/api/clear", "/api/wifi/sta", "/api/wifi/mode", "/api/wifi/forget", "/api/wr01") or (u.path == "/api/time" and bj.get("force"))
        if need and not _is_admin(self, bj):
            return self.deny()
        if u.path == "/api/config":
            try:
                if bj.get("tgToken"): CFG["tgSet"] = True
                CFG.update({k: v for k, v in bj.items() if k not in ("auth", "token", "password", "tgToken")})
            except Exception: pass
            return self.js({"ok": True, "reboot": False})
        if u.path in ("/api/restart", "/api/reboot", "/api/clear"):
            return self.js({"ok": True})
        if u.path == "/api/time":
            return self.js({"used": True})
        if u.path == "/api/wifi/sta":
            try: b = json.loads(body)
            except Exception: b = {}
            ssid = (b.get("ssid") or "").strip()
            if not ssid: return self.js({"error": "SSID required"}, 400)
            CFG["staSsid"] = ssid
            if b.get("saveOnly"):
                STA.update({"state": "waiting", "ip": "", "inet": False, "err": ""})
            else:
                STA.update({"state": "connected", "ip": "192.168.43.18", "rssi": -54, "gw": "192.168.43.1", "inet": True, "err": ""})
            return self.js({"ok": True, "saved": True, "saveOnly": bool(b.get("saveOnly")), "state": STA["state"], "ssid": ssid})
        if u.path == "/api/wifi/mode":
            b = json.loads(body)
            m = (b.get("mode") or "").lower()
            if m not in ("both", "ap", "sta"):
                return self.js({"error": "mode must be both, ap, or sta"}, 400)
            if m == "sta" and not CFG.get("staSsid"):
                return self.js({"error": "save a phone hotspot first"}, 400)
            CFG["wifiMode"] = m
            if m != "sta":
                STA["fallback"] = False; STA["fallbackMsg"] = ""
            return self.js({"ok": True, "mode": m, "apUp": m != "sta", "staIp": STA.get("ip") or "", "apIp": "192.168.4.1", "mdns": "weather.local", "apSsid": CFG["apSsid"], "staSsid": CFG.get("staSsid") or ""})
        if u.path == "/api/wifi/forget":
            CFG["staSsid"] = ""
            STA.update({"state": "off", "ip": "", "inet": False, "err": "", "rssi": 0, "gw": ""})
            return self.js({"ok": True})
        if u.path == "/api/wr01":
            b = json.loads(body); cmds = b.get("cmds") or [b.get("cmd", "")]
            fake = {"?1": "22354", "?2": "1", "?5": "0", "?6": "0", "?12": "1152", "?19": "1", "?20": "32"}
            return self.js({"replies": [{"cmd": c, "reply": fake.get(c, "OK")} for c in cmds]})
        return self.js({"ok": True, "used": False})

if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    print("Preview: http://localhost:%d  (simulated WR-01 data)" % port)
    ThreadingHTTPServer(("0.0.0.0", port), H).serve_forever()
