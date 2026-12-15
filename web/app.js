/* Sedgefield Wind dashboard – no external dependencies, works fully offline on the hotspot. */
'use strict';
/* ===== Header drop-down menu =====
   Add your own entries here: { label, icon (SVG path d), href: '#page' or '#page/elementId' or a URL,
   or action: () => {...} }, optional danger: true, sep: true for a divider, newTab: true. */
const MENU = [
  { admin: true, label: 'Set Wi-Fi', icon: 'M2 9a15 15 0 0120 0M5 12.5a10 10 0 0114 0M8.5 16a5 5 0 017 0M12 19.5h.01', href: '#settings/wifiCard' },
  { admin: true, label: 'Setup GSM', icon: 'M5 20V10M9.5 20v-6M14 20V7M18.5 20V4', href: '#gsm' },
  { admin: true, label: 'GSM modem settings', icon: 'M4 6h16v12H4zM8 10h8M8 14h5', href: '#settings/gsmCard' },
  { admin: true, label: 'Download data', icon: 'M12 3v12M7 10l5 5 5-5M4 20h16', href: '#download' },
  { label: 'Offline viewer', icon: 'M3 5h18v12H3zM8 21h8M12 17v4', href: '/viewer.htm', newTab: true },
  { admin: true, label: 'Help · phone & forecast', icon: 'M12 21a9 9 0 110-18 9 9 0 010 18zM9.5 9a2.5 2.5 0 115 .5c0 1.5-2.5 2-2.5 3.5M12 17v.5', href: '#phone' },
  { sep: true },
  { admin: true, label: 'Wiring', icon: 'M3 6h7v12H3zM14 6h7v12h-7zM10 10h4M10 14h4', href: '#wiring' },
  { admin: true, label: 'Site / coordinates', icon: 'M12 21s-7-6.5-7-12a7 7 0 0114 0c0 5.5-7 12-7 12z', href: '#site' },
  { admin: true, label: 'Calibrate', icon: 'M4 18L18 4M14 4h4v4M6 14l4 4', href: '#settings/calCard' },
  { admin: true, label: 'Alerts / limits', icon: 'M12 3l10 18H2zM12 10v5M12 18v.5', href: '#settings/alertCard' },
  { admin: true, label: 'Set time', icon: 'M12 7v5l3 2M12 21a9 9 0 110-18 9 9 0 010 18z', href: '#tools/timeCard' },
  { admin: true, label: 'System status', icon: 'M3 12h4l3-8 4 16 3-8h4', href: '#status' },
  { admin: true, label: 'Firmware update', icon: 'M12 16V4M7 9l5-5 5 5M4 20h16', href: '#tools/otaCard' },
  { admin: true, label: 'Backup / restore settings', icon: 'M5 4h11l3 3v13H5zM8 4v5h7V4M8 20v-6h8v6', href: '#tools/backupCard' },
  { admin: true, label: 'Clear / reset data', icon: 'M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13', href: '#tools/clearCard', danger: true },
  { sep: true },
  { admin: true, label: 'Restart server', icon: 'M20 12a8 8 0 11-3-6.2M20 4v5h-5', action: () => restartStation(), danger: true },
  { admin: true, label: 'About', icon: 'M12 11v6M12 7.5v.5M12 21a9 9 0 110-18 9 9 0 010 18z', href: '#about' },
];
const $ = (s, r = document) => r.querySelector(s), $$ = (s, r = document) => [...r.querySelectorAll(s)];
const S = { cfg: null, live: null, units: localStorage.getItem('units'),
  trace: [], h3: [], hist: null, histRange: '24h', zoom: null, page: 'live', wx: null, timeSent: false };
const U = { kmh: { f: 3.6, l: 'km/h' }, kts: { f: 1.943844, l: 'kt' }, ms: { f: 1, l: 'm/s' }, mph: { f: 2.236936, l: 'mph' } };
const unit = () => S.units || (S.cfg && S.cfg.units) || 'kmh';
const cv = ms => ms * U[unit()].f;
// Plausibility caps (same numbers as the firmware: src/sample_logic.h). Anything above is a garbled frame, not weather.
const CAP_AVG = 120 / 3.6, CAP_GUST = 150 / 3.6, CAP_GADD = 30 / 3.6;
function capSpd(v) { return v != null && isFinite(v) && v >= 0 && v <= CAP_AVG ? v : null; }
function capGust(g, s) { if (g == null || !isFinite(g) || g < 0 || g > CAP_GUST) return null; if (s != null && isFinite(s) && g > s * 4 + CAP_GADD) return null; return g; }
// Upper end for a y axis: ignores the top 1 % (>=100 points) or one lone spike (smaller sets), so one bad value cannot squash a chart.
function robustMax(vals, floor) {
  const v = vals.filter(x => x != null && isFinite(x)).sort((a, b) => a - b), n = v.length; let m = floor || 1;
  if (!n) return m;
  let top = v[n - 1];
  // 99th percentile must exclude the top 1 % — ceil(0.99*(n-1)) is the last index when n=100, which kept a lone spike as the axis max.
  if (n >= 100) top = v[Math.max(0, Math.ceil(n * 0.99) - 1)];
  else if (n >= 3 && top > 3 * v[n - 2] + 5) top = v[n - 2];
  return Math.max(m, top);
}
const sp = (ms, d = 1) => (ms == null || ms < 0 || isNaN(ms)) ? '–' : cv(ms).toFixed(unit() === 'ms' ? 1 : d);
const CARD = ['N', 'NNE', 'NE', 'ENE', 'E', 'ESE', 'SE', 'SSE', 'S', 'SSW', 'SW', 'WSW', 'W', 'WNW', 'NW', 'NNW'];
const card = d => (d == null || d < 0) ? '–' : CARD[Math.round(((d % 360) + 360) % 360 / 22.5) % 16];
const tzMin = () => (S.cfg ? S.cfg.tzOffsetMin : 120);
const lt = t => new Date((t + tzMin() * 60) * 1000);
const cssH = c => +(c.dataset.h || (c.dataset.h = c.getAttribute('height')));
const cvar = n => getComputedStyle(document.documentElement).getPropertyValue(n).trim() || '#888';
const crgba = (a, fb) => `rgba(${cvar('--cy-rgb') || '58,214,255'},${a})`;
const paint = c => c === 'accent' ? (cvar('--cy') || '#3ad6ff') : (typeof c === 'string' && c.startsWith('accent:') ? crgba(c.slice(7)) : c);
function num(v, def) {
  if (v == null || v === '') return def;
  if (typeof v === 'number') return Number.isFinite(v) ? v : def;
  const n = parseFloat(String(v).trim().replace(/\s/g, '').replace(',', '.'));
  return Number.isFinite(n) ? n : def;
}
function inputNum(i, def) {
  if (!i) return def;
  if (i.type === 'number' && Number.isFinite(i.valueAsNumber)) return i.valueAsNumber;
  return num(i.value, def);
}
const pad = n => String(n).padStart(2, '0');
const fmtHM = t => { const d = lt(t); return pad(d.getUTCHours()) + ':' + pad(d.getUTCMinutes()); };
const fmtHMS = t => { const d = lt(t); return fmtHM(t) + ':' + pad(d.getUTCSeconds()); };
const fmtDay = t => { const d = lt(t); return pad(d.getUTCDate()) + '/' + pad(d.getUTCMonth() + 1); };
const fmtFull = t => fmtDay(t) + ' ' + fmtHM(t);
const tzLbl = () => tzMin() === 120 ? 'SAST' : 'UTC' + (tzMin() >= 0 ? '+' : '') + tzMin() / 60;
function toast(m) { const t = $('#toast'); t.textContent = m; t.style.display = 'block'; clearTimeout(t._h); t._h = setTimeout(() => t.style.display = 'none', 2600); }
const esc = v => String(v == null ? '' : v).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const ADMIN_PAGES = { site: 1, wiring: 1, gsm: 1, phone: 1, settings: 1, download: 1, status: 1, tools: 1, about: 1 };
const AUTH_IDLE_MS = 30 * 60 * 1000;
const auth = () => sessionStorage.getItem('adminToken') || '';
function authHeaders() { const t = auth(); return t ? { 'X-Auth': t } : {}; }
async function api(path, opt = {}, ms = 8000) {
  const c = new AbortController(); const h = setTimeout(() => c.abort(), ms);
  try {
    const headers = Object.assign({}, opt.headers || {});
    if (auth() && !headers['X-Auth'] && !headers['Authorization']) headers['X-Auth'] = auth();
    const r = await fetch(path, Object.assign({}, opt, { headers, signal: c.signal }));
    if (!r.ok) {
      let m = String(r.status);
      if (r.status === 400 || r.status === 401) { try { m = (await r.json()).error || m; } catch (e) { } }
      throw new Error(m);
    }
    return r;
  } finally { clearTimeout(h); }
}
const jget = async (p, ms) => (await api(p, {}, ms)).json();
const jpost = async (p, b, ms) => (await api(p, { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Auth': auth() }, body: JSON.stringify(b || {}) }, ms)).json();
function touchAuth() { if (auth()) S._authAt = Date.now(); }
function applyAdminUI(on) {
  S.admin = !!on;
  document.documentElement.classList.toggle('admin', !!on);
  const signed = $('#navSigned'); if (signed) signed.hidden = !on;
  if (typeof buildMenu === 'function') buildMenu();
  if (on && S.live && typeof renderLive === 'function') renderLive();
}
async function logout(quiet) {
  const tok = auth();
  sessionStorage.removeItem('adminToken');
  sessionStorage.removeItem('auth');
  S._authAt = 0;
  if (tok) { try { await fetch('/api/logout', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Auth': tok } }); } catch (e) { } }
  applyAdminUI(false);
  if (ADMIN_PAGES[S.page]) {
    if (location.hash && location.hash !== '#live') location.hash = '#live';
    else route();
  }
  if (!quiet) toast('Signed out');
}
function checkAuthIdle() {
  if (!auth() || !S.admin) return;
  if (S._authAt && Date.now() - S._authAt > AUTH_IDLE_MS) { logout(true); toast('Signed out after 30 minutes idle'); }
}
let _authWait = null;
// Server-side lockout (5 wrong passwords -> 30 min). The pop-up shows attempts left / time remaining.
function renderAuthLock(st) {
  const el = $('#authLeft'), btn = $('#authSubmit'), pw = $('#authModalPw'); if (!el) return;
  clearInterval(S._lockT);
  if (st && st.locked && st.retrySec > 0) {
    const until = Date.now() + st.retrySec * 1000;
    const draw = () => {
      const left = Math.max(0, Math.ceil((until - Date.now()) / 1000));
      if (!left) { clearInterval(S._lockT); btn.disabled = false; pw.disabled = false; el.className = 'small muted'; el.textContent = 'Sign-in unlocked – 5 attempts.'; return; }
      el.className = 'small err'; el.textContent = `Too many wrong passwords. Sign-in is locked for ${Math.floor(left / 60)}:${String(left % 60).padStart(2, '0')}.`;
    };
    btn.disabled = true; pw.disabled = true; pw.value = ''; el.hidden = false; draw(); S._lockT = setInterval(draw, 1000);
  } else {
    btn.disabled = false; pw.disabled = false;
    const n = st && st.left != null ? st.left : 5;
    el.hidden = n >= 5; el.className = 'small ' + (n <= 2 ? 'err' : 'muted');
    el.textContent = `${n} attempt${n === 1 ? '' : 's'} left before sign-in locks for 30 minutes.`;
  }
}
async function fetchAuthState() { try { renderAuthLock(await (await fetch('/api/authstate', { cache: 'no-store' })).json()); } catch (e) { renderAuthLock(null); } }
function closeAuthModal() {
  const sh = $('#authModal'); if (!sh) return;
  sh.classList.remove('open');
  setTimeout(() => { if (!sh.classList.contains('open')) sh.hidden = true; }, 250);
  const err = $('#authModalErr'); if (err) err.classList.add('hide');
  const pw = $('#authModalPw'); if (pw) { pw.value = ''; pw.type = 'password'; }
  clearInterval(S._lockT);
  const eye = $('#authEye'); if (eye) eye.textContent = 'Show';
}
function showAuthModal(why, opts) {
  opts = opts || {};
  const sh = $('#authModal'); if (!sh) return Promise.resolve(false);
  if (_authWait) { const prev = _authWait; _authWait = null; prev(false); }
  $('#authTitle').textContent = opts.title || 'Admin sign in';
  $('#authWhy').textContent = why || 'Enter the admin password to continue.';
  const err = $('#authModalErr'); err.classList.add('hide'); err.textContent = 'Wrong password.';
  const pw = $('#authModalPw'); pw.type = 'password'; pw.value = '';
  $('#authEye').textContent = 'Show';
  sh.hidden = false; renderAuthLock(null); fetchAuthState();
  requestAnimationFrame(() => sh.classList.add('open'));
  setTimeout(() => { try { pw.focus(); } catch (e) { } }, 60);
  return new Promise(resolve => { _authWait = ok => { _authWait = null; closeAuthModal(); resolve(ok); }; });
}
async function submitAuthModal() {
  const pw = ($('#authModalPw').value || '');
  const err = $('#authModalErr');
  if (!pw) { err.textContent = 'Enter the admin password.'; err.classList.remove('hide'); return; }
  if (S._authNeedPass) {
    const done = _authWait; _authWait = null; S._authNeedPass = false; closeAuthModal(); if (done) done(pw); return;
  }
  try {
    const r = await fetch('/api/login', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ password: pw }) });
    const j = await r.json().catch(() => ({}));
    if (!r.ok || !j.token) {
      err.textContent = j.locked ? 'Locked.' : (j.error === 'wrong password' ? 'Wrong password.' : (j.error || 'Wrong password.'));
      err.classList.toggle('hide', !!j.locked); renderAuthLock(j);
      if (!j.locked) { $('#authModalPw').focus(); $('#authModalPw').select(); }
      return;
    }
    sessionStorage.setItem('adminToken', j.token);
    sessionStorage.removeItem('auth');
    touchAuth();
    applyAdminUI(true);
    try { await loadCfg(); } catch (e) { }
    const after = S._afterLogin; S._afterLogin = '';
    const done = _authWait; _authWait = null; closeAuthModal();
    if (done) done(true);
    if (after) location.hash = after;
  } catch (e) { err.textContent = 'Could not reach the station.'; err.classList.remove('hide'); }
}
async function ensureAuth(why) {
  if (auth()) {
    try { await api('/api/session', {}, 5000); applyAdminUI(true); touchAuth(); return true; }
    catch (e) { sessionStorage.removeItem('adminToken'); applyAdminUI(false); }
  }
  return !!(await showAuthModal(why || 'Enter the admin password to continue.'));
}
async function promptPassword(why) {
  S._authNeedPass = true;
  const v = await showAuthModal(why || 'Enter the admin password.', { title: 'Admin password' });
  S._authNeedPass = false;
  return v || '';
}
async function withAuth(fn, why) {
  if (!await ensureAuth(why)) return;
  try { return await fn(); }
  catch (e) {
    const msg = (e && e.message) || '';
    if (msg === '401' || /admin password|wrong password|required/i.test(msg)) {
      sessionStorage.removeItem('adminToken'); applyAdminUI(false);
      if (!await ensureAuth('Sign in again to continue.')) return;
      return await fn();
    }
    throw e;
  }
}
async function restoreSession() {
  if (!auth()) { applyAdminUI(false); return; }
  try { await api('/api/session', {}, 5000); touchAuth(); applyAdminUI(true); }
  catch (e) { sessionStorage.removeItem('adminToken'); applyAdminUI(false); }
}
function bindAuthModal() {
  if (bindAuthModal.ok) return; bindAuthModal.ok = true;
  const finish = ok => { const d = _authWait; _authWait = null; closeAuthModal(); if (d) d(ok); };
  if ($('#authCancel')) $('#authCancel').onclick = () => finish(false);
  if ($('#authBackdrop')) $('#authBackdrop').onclick = () => finish(false);
  if ($('#authSubmit')) $('#authSubmit').onclick = () => submitAuthModal();
  if ($('#authModalPw')) $('#authModalPw').addEventListener('keydown', e => { if (e.key === 'Enter') { e.preventDefault(); submitAuthModal(); } });
  if ($('#authEye')) $('#authEye').onclick = () => {
    const i = $('#authModalPw'); const show = i.type === 'password';
    i.type = show ? 'text' : 'password'; $('#authEye').textContent = show ? 'Hide' : 'Show';
  };
  if ($('#navSignIn')) $('#navSignIn').onclick = () => { $('#nav').classList.remove('open'); ensureAuth('Enter the admin password to unlock settings and tools.'); };
  if ($('#navSignOut')) $('#navSignOut').onclick = () => { $('#nav').classList.remove('open'); logout(); };
  document.addEventListener('pointerdown', touchAuth, { passive: true });
  document.addEventListener('keydown', e => {
    touchAuth();
    if (e.key === 'Escape' && $('#authModal') && !$('#authModal').hidden) { e.preventDefault(); e.stopPropagation(); finish(false); }
  }, true);
  setInterval(checkAuthIdle, 15000);
}
function speedColor(ms) { // km/h based palette suited to paragliding
  const k = ms * 3.6; const st = [[0, [80, 120, 170]], [8, [58, 214, 255]], [16, [54, 227, 154]], [24, [255, 220, 70]], [32, [255, 140, 60]], [42, [255, 84, 112]], [60, [200, 80, 255]]];
  for (let i = 1; i < st.length; i++) if (k <= st[i][0]) { const [a, ca] = st[i - 1], [b, cb] = st[i]; const f = (k - a) / (b - a); return `rgb(${ca.map((v, j) => Math.round(v + (cb[j] - v) * f)).join(',')})`; }
  return 'rgb(200,80,255)';
}

/* ---------------- compass (SVG) ---------------- */
const NS = 'http://www.w3.org/2000/svg';
function el(tag, attrs, parent) { const e = document.createElementNS(NS, tag); for (const k in attrs) e.setAttribute(k, attrs[k]); if (parent) parent.appendChild(e); return e; }
function pol(r, deg) { const a = (deg - 90) * Math.PI / 180; return [r * Math.cos(a), r * Math.sin(a)]; }
function arcPath(r1, r2, a0, a1) {
  let span = ((a1 - a0) % 360 + 360) % 360; if (span === 0) span = 359.9; const large = span > 180 ? 1 : 0; const b = a0 + span;
  const [x1, y1] = pol(r2, a0), [x2, y2] = pol(r2, b), [x3, y3] = pol(r1, b), [x4, y4] = pol(r1, a0);
  return `M${x1} ${y1}A${r2} ${r2} 0 ${large} 1 ${x2} ${y2}L${x3} ${y3}A${r1} ${r1} 0 ${large} 0 ${x4} ${y4}Z`;
}
class Compass {
  constructor(host, small) {
    this.svg = el('svg', { viewBox: '-160 -160 320 320' }, host); this.small = small; this.rot = 0; this.cum = null;
    const s = this.svg; el('circle', { r: 150, fill: cvar('--dial'), stroke: cvar('--line'), 'stroke-width': 1.5 }, s);
    this.rotor = el('g', { class: 'needle' }, s); const R = this.rotor;
    this.win = el('path', { fill: 'rgba(54,227,154,.13)', stroke: 'rgba(54,227,154,.5)', 'stroke-width': 1 }, R);
    el('circle', { r: 118, fill: 'none', stroke: cvar('--grid2') }, R); el('circle', { r: 80, fill: 'none', stroke: cvar('--grid2'), 'stroke-dasharray': '2 4' }, R);
    for (let d = 0; d < 360; d += 5) { const big = d % 30 === 0; const [x1, y1] = pol(150, d), [x2, y2] = pol(big ? 136 : 143, d); el('line', { x1, y1, x2, y2, stroke: big ? cvar('--mut') : cvar('--line2'), 'stroke-width': big ? 1.6 : 1 }, R); }
    for (let d = 30; d < 360; d += 30) { if (d % 90 === 0) continue; const [x, y] = pol(126, d); const t = el('text', { x, y: y + 3.5, 'text-anchor': 'middle', fill: cvar('--mut'), 'font-size': 9, 'font-family': 'monospace', transform: '' }, R); t.textContent = d; this.lbls = (this.lbls || []).concat([[t, x, y]]); }
    [['N', 0, '#ff5470'], ['E', 90, cvar('--txt')], ['S', 180, cvar('--txt')], ['W', 270, cvar('--txt')]].forEach(([c, d, col]) => { const [x, y] = pol(124, d); const t = el('text', { x, y: y + 6, 'text-anchor': 'middle', fill: col, 'font-size': 17, 'font-weight': 700, 'font-family': 'system-ui' }, R); t.textContent = c; this.lbls.push([t, x, y]); });
    this.spread = el('path', { fill: 'rgba(180,140,255,.22)', stroke: 'rgba(180,140,255,.6)', class: 'spread' }, R);
    this.launch = el('g', {}, R); el('path', { d: 'M0 -150L-9 -134L9 -134Z', fill: '#ffc046' }, this.launch);
        this.vane = el('g', {}, R); el('circle', { cx: 0, cy: -104, r: 3, fill: 'none', stroke: cvar('--dim') }, this.vane); const vt = el('text', { x: 0, y: -94, 'text-anchor': 'middle', fill: cvar('--dim'), 'font-size': 7, 'font-family': 'monospace' }, this.vane); vt.textContent = 'vane N';
    this.ndl = el('g', {}, R); this.shown = null;
    el('path', { d: 'M0 -112 L0 70', stroke: crgba(.25), 'stroke-width': 10, 'stroke-linecap': 'round' }, this.ndl);
    el('path', { d: 'M-7 -116 L7 -116 L3 40 L11 40 L0 74 L-11 40 L-3 40 Z', fill: cvar('--cy'), stroke: cvar('--txt'), 'stroke-width': .6 }, this.ndl);
    el('circle', { r: small ? 32 : 46, fill: cvar('--dial'), stroke: cvar('--line'), 'stroke-width': 1.5 }, s);
    this.t1 = el('text', { y: small ? 6 : 4, 'text-anchor': 'middle', fill: cvar('--txt'), 'font-size': small ? 20 : 28, 'font-weight': 700, 'font-family': 'ui-monospace,monospace' }, s);
    this.t2 = el('text', { y: small ? 20 : 22, 'text-anchor': 'middle', fill: cvar('--dim'), 'font-size': 10, 'font-family': 'ui-monospace,monospace' }, s);
    this.t3 = el('text', { y: -16, 'text-anchor': 'middle', fill: cvar('--cy'), 'font-size': 11, 'font-weight': 700, 'font-family': 'ui-monospace,monospace' }, s);
    this.upLbl = el('text', { x: 0, y: -153, 'text-anchor': 'middle', fill: cvar('--mut'), 'font-size': 8, 'font-family': 'monospace' }, s);
  }
  anim(target) { // critically-damped follower: glides toward each new reading (~1 Hz) with no stop-start
    this.target = target; if (this.shown == null) this.shown = target;
    if (this.raf) return; let last = performance.now();
    const step = now => { const dt = Math.min(0.1, (now - last) / 1000); last = now; const diff = this.target - this.shown;
      this.shown += diff * (1 - Math.exp(-dt / 0.28)); this.ndl.setAttribute('transform', `rotate(${this.shown})`);
      if (Math.abs(this.target - this.shown) > 0.05) this.raf = requestAnimationFrame(step); else { this.shown = this.target; this.ndl.setAttribute('transform', `rotate(${this.shown})`); this.raf = 0; } };
    this.raf = requestAnimationFrame(step); }
  update({ dir, sd, launch, vane, dmin, dmax, up, t1, t2, t3 }) {
    this.rotor.setAttribute('transform', `rotate(${-up})`);
    this.lbls.forEach(([t, x, y]) => t.setAttribute('transform', `rotate(${up} ${x} ${y - 3})`));
    this.upLbl.textContent = up ? `▲ ${Math.round(up)}° (launch view)` : '';
    this.win.setAttribute('d', arcPath(118, 150, dmin, dmax));
    this.launch.setAttribute('transform', `rotate(${launch})`); this.vane.setAttribute('transform', `rotate(${vane})`);
    if (dir != null && dir >= 0) {
      if (this.cum == null) this.cum = dir; else { let d = dir - (this.cum % 360 + 360) % 360; if (d > 180) d -= 360; if (d < -180) d += 360; this.cum += d; }
      this.anim(this.cum); this.ndl.style.opacity = 1;
      const s2 = Math.max(4, Math.min(90, sd || 0)); this.spread.setAttribute('d', arcPath(92, 104, dir - s2, dir + s2));
    } else { this.ndl.style.opacity = .15; this.spread.setAttribute('d', ''); }
    this.t1.textContent = t1; this.t2.textContent = t2; this.t3.textContent = t3 || '';
  }
}

/* ---------------- canvas time chart ---------------- */
class TChart {
  constructor(canvas, o) {
    const pad0 = [10, o && o.right ? 34 : 10, 22, 38];
    if (o && o.yLabel && !o.pad) pad0[3] = 48;
    if (o && o.xLabel && !o.pad) pad0[2] = 34;
    this.c = canvas; this.o = Object.assign({ pad: pad0, yMin: 0 }, o); canvas.style.height = cssH(canvas) + 'px'; this.rows = []; this.hx = null;
    this.tip = document.createElement('div'); this.tip.className = 'tip'; canvas.parentNode.appendChild(this.tip);
    const pos = e => { const r = this.c.getBoundingClientRect(); const p = e.touches ? e.touches[0] : e; return [p.clientX - r.left, p.clientY - r.top]; };
    const move = e => { const [x, y] = pos(e); this.hx = x; this.hy = y; if (this.drag != null) this.dragTo = x; this.draw(); };
    canvas.addEventListener('mousemove', move); canvas.addEventListener('touchmove', move, { passive: true });
    canvas.addEventListener('mouseleave', () => { this.hx = null; this.hy = null; this.drag = null; this.draw(); });
    canvas.addEventListener('touchend', () => { setTimeout(() => { this.hx = null; this.draw(); }, 1800); });
    if (o.onZoom) {
      canvas.addEventListener('mousedown', e => { if (e.shiftKey || e.button === 2) return; this.drag = pos(e)[0]; this.dragTo = null; });
      canvas.addEventListener('mouseup', () => { if (this.drag != null && this.dragTo != null && Math.abs(this.dragTo - this.drag) > 12) { const a = this.xt(Math.min(this.drag, this.dragTo)), b = this.xt(Math.max(this.drag, this.dragTo)); o.onZoom(a, b); } this.drag = null; this.draw(); });
    }
    if (o.onView) { // wheel = zoom around cursor, shift+drag or right-drag = pan (used by the offline viewer)
      canvas.addEventListener('wheel', e => { e.preventDefault(); const t = this.xt(pos(e)[0]), k = e.deltaY > 0 ? 1.25 : 0.8; o.onView(t - (t - this.t0) * k, t + (this.t1 - t) * k); }, { passive: false });
      canvas.addEventListener('mousedown', e => { if (e.shiftKey || e.button === 2) { this.pan = [pos(e)[0], this.t0, this.t1]; this.drag = null; e.preventDefault(); } });
      canvas.addEventListener('contextmenu', e => e.preventDefault());
      window.addEventListener('mousemove', e => { if (!this.pan) return; const dt = (pos(e)[0] - this.pan[0]) / (this.W - this.o.pad[1] - this.o.pad[3]) * (this.pan[2] - this.pan[1]); o.onView(this.pan[1] - dt, this.pan[2] - dt); });
      window.addEventListener('mouseup', () => { this.pan = null; });
    }
    if (o.onZoom || o.onView) {   // mobile: pinch zoom, one-finger horizontal pan; vertical drags still scroll the page
      const tpos = ev => { const r = this.c.getBoundingClientRect(); return [ev.clientX - r.left, ev.clientY - r.top]; };
      const dist = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1]);
      canvas.addEventListener('touchstart', e => {
        if (e.touches.length >= 2 && o.onView) {
          e.preventDefault();
          const a = tpos(e.touches[0]), b = tpos(e.touches[1]);
          this._gest = { mode: 'pinch', t0: this.t0, t1: this.t1, mid: this.xt((a[0] + b[0]) / 2), d0: dist(a, b) || 1 };
          this.drag = null;
        } else if (e.touches.length === 1) {
          const [x, y] = tpos(e.touches[0]);
          this._gest = { mode: 'maybe', x0: x, y0: y, t0: this.t0, t1: this.t1 };
        }
      }, { passive: false });
      canvas.addEventListener('touchmove', e => {
        const g = this._gest; if (!g) return;
        if (e.touches.length >= 2 && o.onView) {
          e.preventDefault();
          const a = tpos(e.touches[0]), b = tpos(e.touches[1]);
          if (g.mode !== 'pinch') { g.mode = 'pinch'; g.t0 = this.t0; g.t1 = this.t1; g.mid = this.xt((a[0] + b[0]) / 2); g.d0 = dist(a, b) || 1; }
          const k = g.d0 / (dist(a, b) || 1), mid = g.mid;
          let t0 = mid - (mid - g.t0) * k, t1 = mid + (g.t1 - mid) * k;
          if (t1 - t0 < 120) { const m = (t0 + t1) / 2; t0 = m - 60; t1 = m + 60; }
          o.onView(t0, t1);
        } else if (g.mode === 'scroll' || e.touches.length !== 1) {
          return;
        } else {
          const [x, y] = tpos(e.touches[0]), dx = x - g.x0, dy = y - g.y0;
          if (g.mode === 'maybe') {
            if (Math.hypot(dx, dy) < 10) return;
            if (Math.abs(dy) > Math.abs(dx) * 1.15) { g.mode = 'scroll'; return; }  // let the page scroll
            if (o.onView) g.mode = 'pan';
            else if (o.onZoom) { g.mode = 'select'; this.drag = g.x0; this.dragTo = x; }
            else { g.mode = 'scroll'; return; }
          }
          if (g.mode === 'pan') {
            e.preventDefault();
            const iw = (this.W || this.c.clientWidth) - this.o.pad[1] - this.o.pad[3];
            const dt = (g.x0 - x) / Math.max(1, iw) * (g.t1 - g.t0);
            o.onView(g.t0 + dt, g.t1 + dt);
          } else if (g.mode === 'select') {
            e.preventDefault(); this.dragTo = x; this.hx = x; this.draw();
          }
        }
      }, { passive: false });
      canvas.addEventListener('touchend', e => {
        const g = this._gest;
        if (g && g.mode === 'select' && o.onZoom && this.drag != null && this.dragTo != null && Math.abs(this.dragTo - this.drag) > 12)
          o.onZoom(this.xt(Math.min(this.drag, this.dragTo)), this.xt(Math.max(this.drag, this.dragTo)));
        if (e.touches.length === 0) { this._gest = null; this.drag = null; }
      });
      canvas.addEventListener('touchcancel', () => { this._gest = null; this.drag = null; });
    }
    new ResizeObserver(() => this.draw()).observe(canvas);
  }
  set(rows, t0, t1) { this.rows = rows || []; this.t0 = t0 != null ? t0 : (rows.length ? rows[0].t : 0); this.t1 = t1 != null ? t1 : (rows.length ? rows[rows.length - 1].t : 1); if (this.t1 <= this.t0) this.t1 = this.t0 + 60; this.draw(); }
  xt(x) { const [pt, pr, pb, pl] = this.o.pad; return this.t0 + (x - pl) / (this.W - pl - pr) * (this.t1 - this.t0); }
  draw() {
    const c = this.c, dpr = window.devicePixelRatio || 1, W = c.clientWidth, H = cssH(c);
    if (!W) return; this.W = W; this.H = H;
    if (c.width !== Math.round(W * dpr) || c.height !== Math.round(H * dpr)) { c.width = Math.round(W * dpr); c.height = Math.round(H * dpr); }
    const g = c.getContext('2d'); g.setTransform(dpr, 0, 0, dpr, 0, 0); g.clearRect(0, 0, W, H);
    const [pt, pr, pb, pl] = this.o.pad, o = this.o, rows = this.rows, iw = W - pl - pr, ih = H - pt - pb;
    const X = t => pl + (t - this.t0) / (this.t1 - this.t0) * iw;
    // y range
    let yMax = o.yMax != null ? o.yMax : 1, yMin = o.yMin;
    if (o.yMax == null) { const all = []; for (const r of rows) for (const s of o.series) { const v = s.v(r), v2 = s.v2 ? s.v2(r) : null; if (v != null && isFinite(v)) all.push(v); if (v2 != null && isFinite(v2)) all.push(v2); } const bn = typeof o.bands === 'function' ? o.bands() : o.bands; if (bn) for (const b of bn) { if (b && b.to != null) all.push(b.to); } yMax = niceMax(robustMax(all, yMax) * 1.08); }
    const Y = v => pt + ih - (Math.min(v, yMax) - yMin) / (yMax - yMin) * ih;   // values above the robust range are clipped to the top edge
    // grid
    g.font = '10px ui-monospace,Menlo,monospace'; g.fillStyle = cvar('--mut'); g.strokeStyle = cvar('--grid'); g.lineWidth = 1;
    const yt = o.yTicks || niceTicks(yMin, yMax, Math.max(3, Math.floor(ih / 38)));
    g.textAlign = 'right'; g.textBaseline = 'middle';
    for (const v of yt) { const y = Math.round(Y(v)) + .5; g.beginPath(); g.moveTo(pl, y); g.lineTo(W - pr, y); g.stroke(); g.fillText(o.yFmt ? o.yFmt(v) : v, pl - 6, y); }
    const bands = typeof o.bands === 'function' ? o.bands() : o.bands; if (bands) for (const b of bands) { g.fillStyle = b.c; const y1 = Y(b.to), y0 = Y(b.from); g.fillRect(pl, y1, iw, y0 - y1); }
    const span = this.t1 - this.t0, xt = timeTicks(this.t0, this.t1, Math.max(3, Math.floor(iw / (o.xTickMinPx || 80))));
    g.textAlign = 'center'; g.textBaseline = 'top'; g.fillStyle = cvar('--mut');
    let lastLabelR = -1e9;
    for (const t of xt) {
      const x = Math.round(X(t)) + .5;
      g.strokeStyle = cvar('--grid'); g.beginPath(); g.moveTo(x, pt); g.lineTo(x, pt + ih); g.stroke();
      const lab = span > 2 * 86400 ? fmtDay(t) : fmtHM(t), tw = g.measureText(lab).width;
      if (x - tw / 2 < lastLabelR + 8 || x - tw / 2 < pl - 2 || x + tw / 2 > W - pr + 4) continue;  // skip crowded labels, keep the grid
      g.fillText(lab, x, pt + ih + 5); lastLabelR = x + tw / 2;
    }
    const yLab = typeof o.yLabel === 'function' ? o.yLabel() : o.yLabel;
    if (yLab) {
      g.save(); g.fillStyle = cvar('--mut'); g.textAlign = 'center'; g.textBaseline = 'middle';
      g.translate(11, pt + ih / 2); g.rotate(-Math.PI / 2); g.fillText(yLab, 0, 0); g.restore();
    }
    const xLab = typeof o.xLabel === 'function' ? o.xLabel() : o.xLabel;
    if (xLab) { g.textAlign = 'center'; g.textBaseline = 'bottom'; g.fillStyle = cvar('--mut'); g.fillText(xLab, pl + iw / 2, H - 1); }
    // series
    g.save(); g.beginPath(); g.rect(pl, pt, iw, ih); g.clip();
    const gapT = o.gap || Infinity;
    for (const s of o.series) {
      if (s.type === 'band') {
        g.fillStyle = paint(s.color); let open = false, seg = [];
        const flush = () => { if (seg.length > 1) { g.beginPath(); seg.forEach((p, i) => i ? g.lineTo(p[0], p[1]) : g.moveTo(p[0], p[1])); for (let i = seg.length - 1; i >= 0; i--) g.lineTo(seg[i][0], seg[i][2]); g.closePath(); g.fill(); } seg = []; };
        let prev = null; for (const r of rows) { const a = s.v(r), b = s.v2(r); if (a == null || b == null) { flush(); continue; } if (prev && r.t - prev > gapT) flush(); seg.push([X(r.t), Y(b), Y(a)]); prev = r.t; } flush();
      } else if (s.type === 'line') {
        g.strokeStyle = paint(s.color); g.lineWidth = s.w || 1.8; g.lineJoin = 'round'; g.setLineDash(s.dash || []); g.beginPath(); let started = false, prev = null;
        for (const r of rows) { const v = s.v(r); if (v == null || !isFinite(v)) { if (!s.skip) started = false; continue; } const x = X(r.t), y = Y(v); if (!started || (prev && r.t - prev > gapT)) { g.moveTo(x, y); started = true; } else g.lineTo(x, y); prev = r.t; }
        g.stroke(); g.setLineDash([]);
        if (s.fill) { /* soft area under line */ g.lineTo(X(this.t1), Y(yMin)); }
      } else if (s.type === 'bar') {
        const bw = Math.max(1, iw / Math.max(1, rows.length) * .75);
        for (const r of rows) { const v = s.v(r); if (!v) continue; g.fillStyle = paint(s.color); const y = Y(v); g.fillRect(X(r.t) - bw / 2, y, bw, Y(yMin) - y); }
      } else if (s.type === 'dots') {
        for (const r of rows) { const v = s.v(r); if (v == null || v < 0) continue; g.fillStyle = s.colorFn ? s.colorFn(r) : paint(s.color); g.beginPath(); g.arc(X(r.t), Y(v), s.r || 2.4, 0, 7); g.fill(); }
      }
    }
    if (o.right) { // secondary axis series (e.g. cumulative rain)
      const R = o.right; let m = 0.5; for (const r of rows) { const v = R.v(r); if (v > m) m = v; } m = niceMax(m * 1.1);
      const Y2 = v => pt + ih - v / m * ih; g.strokeStyle = paint(R.color); g.lineWidth = 1.8; g.beginPath(); let st = false;
      for (const r of rows) { const v = R.v(r); if (v == null) continue; const x = X(r.t), y = Y2(v); st ? g.lineTo(x, y) : g.moveTo(x, y); st = true; } g.stroke();
      g.restore(); g.save(); g.fillStyle = paint(R.color); g.textAlign = 'left'; g.textBaseline = 'middle'; for (const v of niceTicks(0, m, 4)) g.fillText(v, W - pr + 4, Y2(v));
    }
    g.restore();
    // drag selection
    if (this.drag != null && this.dragTo != null) { g.fillStyle = cvar('--sel'); g.fillRect(Math.min(this.drag, this.dragTo), pt, Math.abs(this.dragTo - this.drag), ih); }
    // crosshair + tooltip (theme colours, clamped near the cursor)
    this.tip.style.display = 'none';
    if (this.hx != null && rows.length && this.hx >= pl && this.hx <= W - pr) {
      const t = this.xt(this.hx); let best = null, bd = Infinity; for (const r of rows) { const d = Math.abs(r.t - t); if (d < bd) { bd = d; best = r; } }
      if (best) {
        const x = X(best.t);
        g.strokeStyle = cvar('--cross'); g.lineWidth = 1; g.setLineDash([4, 3]);
        g.beginPath(); g.moveTo(x + .5, pt); g.lineTo(x + .5, pt + ih); g.stroke(); g.setLineDash([]);
        for (const s of o.series) {
          if (s.type === 'band' || s.type === 'bar') continue;
          const v = s.v(best); if (v == null || !isFinite(v)) continue;
          g.beginPath(); g.fillStyle = s.colorFn ? s.colorFn(best) : (paint(s.color) || cvar('--cy'));
          g.strokeStyle = cvar('--panel'); g.lineWidth = 1.5; g.arc(x, Y(v), 3.2, 0, 7); g.fill(); g.stroke();
        }
        const when = (span < 3600 ? fmtHMS(best.t) : fmtFull(best.t)) + ' ' + tzLbl();
        const fallback = r => {
          const out = [];
          if (r.s != null) out.push(`${sp(r.s)} ${U[unit()].l}`);
          if (r.g != null) out.push(`gust ${sp(r.g)} ${U[unit()].l}`);
          return out;
        };
        const lines = [`<b>${when}</b>`].concat((o.tip || fallback)(best));
        this.tip.innerHTML = lines.join('<br>'); this.tip.style.display = 'block';
        this.tip.style.left = '0px'; this.tip.style.top = '0px';
        const tw = this.tip.offsetWidth, th = this.tip.offsetHeight, gap = 10;
        const cx = this.hx, cy = this.hy != null ? this.hy : pt + 8;
        let left = cx + gap; if (left + tw > W - 4) left = cx - tw - gap;
        left = Math.max(4, Math.min(W - tw - 4, left));
        let top = cy - th - gap; if (top < 4) top = cy + gap;
        top = Math.max(4, Math.min(H - th - 4, top));
        this.tip.style.left = left + 'px'; this.tip.style.top = top + 'px';
      }
    }
  }
}
function flySpeedBand() {   // Sedgefield flyable 15–35 km/h, in the viewer's unit
  const k = U[unit()].f / 3.6, lo = 15 * k, hi = 35 * k, dec = unit() === 'ms' ? 1 : 0;
  const lbl = unit() === 'kmh' ? '15–35 km/h' : lo.toFixed(dec) + '–' + hi.toFixed(dec) + ' ' + U[unit()].l;
  return { from: lo, to: hi, lbl };
}
function niceMax(v) { if (v <= 0) return 1; const p = Math.pow(10, Math.floor(Math.log10(v))); for (const m of [1, 1.5, 2, 2.5, 3, 4, 5, 6, 8, 10]) if (v <= m * p) return m * p; return 10 * p; }
function niceTicks(a, b, n) { const raw = (b - a) / n, p = Math.pow(10, Math.floor(Math.log10(raw || 1))); let st = p; for (const m of [1, 2, 2.5, 5, 10]) { st = m * p; if (raw <= st) break; } const out = []; for (let v = Math.ceil(a / st) * st; v <= b + 1e-9; v += st) out.push(+v.toFixed(6)); return out; }
function timeTicks(t0, t1, n) {
  const span = t1 - t0, steps = [60, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200, 86400, 172800, 604800, 1209600, 2592000];
  let st = steps.find(s => span / s <= n) || 2592000; const off = tzMin() * 60, out = [];
  for (let t = Math.ceil((t0 + off) / st) * st - off; t <= t1; t += st) out.push(t); return out;
}

/* ---------------- router ---------------- */
function route() {
  const raw = location.hash || '#live';
  const [p, anchor] = raw.slice(1).split('/');
  let page = $('#pg-' + p) ? p : 'live';
  if (ADMIN_PAGES[page] && !S.admin) {
    S._afterLogin = raw;
    if (location.hash && location.hash !== '#live') history.replaceState(null, '', '#live');
    page = 'live';
    setTimeout(() => {
      ensureAuth('Sign in to open that page.').then(ok => {
        if (ok && S._afterLogin) { const h = S._afterLogin; S._afterLogin = ''; location.hash = h; }
        else S._afterLogin = '';
      });
    }, 0);
  }
  S.page = page;
  $$('section.page').forEach(s => s.classList.toggle('on', s.id === 'pg-' + S.page));
  $$('nav a[data-p], .tabbar a').forEach(a => a.classList.toggle('on', a.dataset.p === S.page));
  $('#nav').classList.remove('open');
  if (S.page === 'history') loadHistory(); if (S.page === 'forecast') loadWeather(); if (S.page === 'site') renderSite(); if (S.page === 'settings') fillSettings();
  if (S.page === 'live') { loadRecent(); renderMapTiles(); } if (S.page === 'download') initDownload(); if (S.page === 'status') loadStatus(); if (S.page === 'tools') { renderTime(); loadOtaInfo(); } if (S.page === 'about') renderAbout(); if (S.page === 'gsm') loadFirmware();
  closeMenu();
  const scroller = $('main');
  if (anchor && $('#' + anchor)) setTimeout(() => { const e = $('#' + anchor); openFoldTarget(e); const go = () => { e.scrollIntoView({ behavior: 'smooth', block: 'start' }); e.style.boxShadow = '0 0 0 2px var(--cy)'; setTimeout(() => e.style.boxShadow = '', 1800); }; setTimeout(go, 320); }, 80); else if (scroller) scroller.scrollTop = 0; else window.scrollTo(0, 0);
}

/* ---------------- live ---------------- */
let compass, siteCompass, cLive;
function compassUp() { return 0; }   // N-up; the Launch-up toggle was removed in 1.2.11
// Live push: Server-Sent Events from the ESP (max 3 viewers), polling as automatic fallback.
function startStream() {
  if (!window.EventSource || S._es || document.hidden || location.protocol === 'file:') return;
  const es = new EventSource('/api/stream'); S._es = es;
  es.onmessage = e => { try { S.live = JSON.parse(e.data); S._lt = Date.now(); S.sseT = Date.now(); setConnState(true); renderLive();
    if (!S.timeSent) { S.timeSent = true; jpost('/api/time', { t: Math.floor(Date.now() / 1000) }).catch(() => {}); } } catch (x) { } };
  es.onerror = () => { S.sseT = 0; setConnState(false); if (es.readyState === 2) { S._es = null; setTimeout(startStream, 3000); } };
}
function stopStream() { if (S._es) { S._es.close(); S._es = null; S.sseT = 0; } }
document.addEventListener('visibilitychange', () => { if (document.hidden) stopStream(); else { startStream(); pollLive(); } });
async function pollLive() {
  try {
    const L = await jget('/api/live', 5000); S.live = L; setConnState(true); renderLive();
    if (!S.timeSent) { S.timeSent = true; jpost('/api/time', { t: Math.floor(Date.now() / 1000) }).catch(() => {}); }
  } catch (e) { setConnState(false); }
}
function setPill(sel, cls, txt) { const p = $(sel); p.className = 'pill ' + cls + (p.classList.contains('hide-m') ? ' hide-m' : ''); p.querySelector('span').textContent = txt; }
function flyWin(C) {
  const w = +((C && C.flyAvgMin) || (S.cfg && S.cfg.flyAvgMin) || (S.live && S.live.tr && S.live.tr.win) || 20);
  return (w === 5 || w === 10 || w === 15 || w === 20 || w === 30) ? w : 20;
}
function winWords(C) { return flyWin(C) + '-minute'; }
function applyWinLabels() {
  const n = flyWin();
  document.querySelectorAll('.winAvg').forEach(e => { e.textContent = n + '-min avg'; });
  document.querySelectorAll('.winGust').forEach(e => { e.textContent = n + '-min gust'; });
  document.querySelectorAll('.winLull').forEach(e => { e.textContent = n + '-min lull'; });
  const adv = document.getElementById('flyAdvice');
  if (adv) adv.textContent = 'Advisory only, based on the ' + n + '-minute average, max gust, min lull and vector-mean direction compared to your limits. Tap the verdict for a full breakdown. Always assess conditions on launch yourself.';
}
function renderLive() {
  const L = S.live, C = S.cfg || {}; if (!L) return; const w = L.w || {}, r = L.r || {}, tr = L.tr || {};
  setPill('#pLink', L.ok ? 'ok' : 'bad', L.ok ? `WR-01 ${L.src.toUpperCase()}` : 'WR-01 no data');
  const n = L.net || {}; setPill('#pNet', n.sta || n.data ? 'ok' : (n.gsm ? 'warn' : ''), n.data ? 'GSM online' : n.sta ? 'Wi-Fi online' : 'offline');
  $('#liveAge').textContent = L.ok ? `updated ${L.age}s ago` : 'no data';
  { const ref = capSpd(w.s2) ?? capSpd(w.s);                                     // garbled-frame caps before anything is shown or charted
    w.s = capSpd(w.s); w.s2 = capSpd(w.s2); tr.a10 = capSpd(tr.a10); tr.l10 = capSpd(tr.l10);
    w.gc = capGust(w.gc, ref); w.g2 = capGust(w.g2, ref); w.g10 = capGust(w.g10, ref); tr.g10 = capGust(tr.g10, ref); }
  const gust = Math.max(w.gc || 0, w.g2 || 0, w.s || 0);
  $('#s10').textContent = sp(tr.a10); $('#g10').textContent = sp(tr.g10); $('#l10').textContent = sp(tr.l10);
  const fs = tr.fly == null ? -1 : tr.fly; const fb = $('#flyBox'); fb.className = 'fly explain ' + (fs < 0 ? 'sx' : 's' + fs);
  $('#flyBadge').textContent = ['NO-GO', 'MARGINAL', 'FLYABLE'][fs] || 'NO DATA';
  applyWinLabels();
  const u = U[unit()].l;
  $('#flyTitle').textContent = fs < 0 ? 'Waiting for data' : `${sp(tr.a10)} ${u} from ${card(tr.d10)}, gust ${sp(tr.g10)} ${u}`;
  const why = $('#flyWhy'); if (why) why.textContent = tr.why || '';
  if (S._explainKind === 'fly') {
    const box = $('#flyDetail');
    if (box && !box.hidden) setDetailBox('#flyDetail', liveExplainHtml('fly'), true, { quiet: true });
    const sh = $('#detailSheet');
    if (sh && !sh.hidden && sh.classList.contains('open') && isPhoneUI()) {
      const body = $('#sheetBody'); if (body) body.innerHTML = liveExplainHtml('fly');
    }
  }
  const f2 = v => (v == null || v < 0) ? '–' : (+v).toFixed(1);
  $('#rRate').textContent = f2(r.rate); $('#rH1').textContent = f2(r.h1); $('#rToday').textContent = f2(r.today); $('#rH24').textContent = f2(r.h24);
  $('#rD7').textContent = f2(r.d7); $('#rD30').textContent = f2(r.d30);
  const tipMm = (r.tipMm > 0 ? r.tipMm : (C.rainPerTip || 0.2794));
  if ($('#rTips')) $('#rTips').textContent = r.tips != null ? String(r.tips) : (r.today > 0 ? String(Math.round(r.today / tipMm)) : '0');
  if ($('#rainHint')) {
    const mm = (+tipMm).toFixed(2).replace(/0+$/, '').replace(/\.$/, '');
    $('#rainHint').textContent = `The bucket only moves these numbers when it tips (${mm} mm each). Between tips they stay still — that is normal.`;
  }
  // Pulse the rainfall tiles when a new tip is accepted (seq increments on the station).
  if (r.seq != null && r.seq > 0 && r.seq !== S._rainSeq) {
    const first = S._rainSeq == null;
    S._rainSeq = r.seq;
    if (!first) {
      const kv = $('#rainKv');
      if (kv) kv.querySelectorAll(':scope > div').forEach(el => { el.classList.remove('rain-tip'); void el.offsetWidth; el.classList.add('rain-tip'); });
    }
  }
  $('#rawDir').textContent = w.draw > 0 ? w.draw : '–';
  compass.update({ dir: w.d, sd: tr.sd, launch: C.launchHeading || 0, vane: C.vaneOffset || 0, dmin: C.dirMin || 0, dmax: C.dirMax || 0, up: compassUp(),
    t1: sp(w.s), t2: U[unit()].l, t3: w.d >= 0 ? `${card(w.d)} ${w.d}°` : 'no vane' });
  // live trace
  if (L.ok && w.s != null) { S.trace.push({ t: L.t, s: w.s, g: gust }); if (S.trace.length > 300) S.trace.shift(); }
  if (S.page === 'live') cLive.set(S.trace, L.t - 600, L.t);
  if (S.admin) {
    const sb = []; const tag = (c, t) => sb.push(`<span class="pill ${c}"><i></i><span>${t}</span></span>`);
    tag(L.tv ? 'ok' : 'warn', `clock ${L.ts}`); tag(L.ok ? 'ok' : 'bad', `${L.baud} baud · ${L.frames} frames`); tag('', n.apUp === false ? 'own hotspot off' : `${n.clients || 0} phone(s) on own hotspot`);
    if (n.sta) tag('ok', `Wi-Fi ${n.ip} ${n.rssi} dBm`);
    else if (n.staState === 'waiting') tag('warn', `Saved · waiting for ${hEsc(n.staSsid)}`);
    else if (n.staState === 'connecting') tag('warn', `Connecting to ${hEsc(n.staSsid)}`);
    else if (n.staState === 'failed') tag('bad', `Wi-Fi ${n.staErr || 'failed'}`);
    if (n.gsm) tag(n.data ? 'ok' : n.reg ? 'warn' : 'bad', `GSM ${n.data ? 'data' : n.reg ? 'reg' : 'search'} CSQ ${n.csq} ${n.op || ''}`);
    if (L.alm) tag('warn', 'WR-01 alarm active'); if (n.upLast) tag(n.upCode === 200 ? 'ok' : 'bad', `upload ${n.upCode}`);
    tag('', `heap ${(L.heap / 1024).toFixed(0)} kB`); tag('', `up ${(L.up / 3600).toFixed(1)} h`);
    { const x = exclText(n); if (x) tag(n.excl === 'sta' ? 'ok' : (n.excl === 'ap' ? '' : 'warn'), x); }
    const bar = $('#statusBar'); if (bar) bar.innerHTML = sb.join('');
    renderUrlBars(); renderStaStatus();
  }
  renderFallbackBanner(); markWifiMode(document);
  renderAlerts(L); markOnline(); if (S.wx && (!S.fvmT || L.t - S.fvmT > 30)) { S.fvmT = L.t; renderFvm(); } renderMapOverlay();
}
function renderAlerts(L) {
  const C = S.cfg || {}, bar = $('#alertBar'), msgs = [], tr = L.tr || {}, r = L.r || {}; let level = 'warn';
  if (!L.ok) msgs.push('<b>Sensor offline</b> – no data from the WR-01 for ' + (L.age >= 0 ? L.age + ' s' : 'a while'));
  if (C.alertOn !== false && L.ok) {
    if (tr.a10 * 3.6 > C.alertWind) { msgs.push(`<b>Strong wind</b> ${sp(tr.a10)} ${U[unit()].l} (limit ${sp(C.alertWind / 3.6)})`); level = 'bad'; }
    if (tr.g10 * 3.6 > C.alertGust) { msgs.push(`<b>Gusts</b> ${sp(tr.g10)} ${U[unit()].l} (limit ${sp(C.alertGust / 3.6)})`); level = 'bad'; }
    if (r.rate > C.alertRain) { msgs.push(`<b>Rain</b> ${r.rate.toFixed(1)} mm/h`); level = 'bad'; }
  }
  bar.classList.toggle('hide', !msgs.length); bar.className = 'alertbar' + (msgs.length ? '' : ' hide') + (level === 'warn' ? ' warn' : '');
  bar.innerHTML = msgs.length ? '⚠ ' + msgs.join(' · ') : '';
}

/* ---------------- connection + Wi-Fi mode ---------------- */
function setConnState(ok) {
  const p = $('#pConn'); if (!p) return;
  if (ok) { p.classList.add('hide'); S._offSince = 0; }
  else { p.classList.remove('hide'); p.className = 'pill warn'; const sp = p.querySelector('span'); if (sp) sp.textContent = 'reconnecting…'; if (!S._offSince) S._offSince = Date.now(); }
}
/* Exclusive Wi-Fi: own hotspot is on only while the phone hotspot has no IP. */
function exclText(n) {
  n = n || {}; const ss = hEsc(n.staSsid || (S.cfg && S.cfg.staSsid) || 'the phone hotspot');
  switch (n.excl) {
    case 'sta': return `Connected to ${ss}, own hotspot off`;
    case 'sta_grace': return `Connected to ${ss}, own hotspot switching off…`;
    case 'searching': return `Own hotspot on, looking for ${ss}`;
    case 'joining': return `Joining ${ss}… own hotspot starts in ~20 s if it can't`;
    case 'ap': return 'Own hotspot on (station hotspot only)';
  }
  return '';
}
function wifiModeOf() { return (S.cfg && S.cfg.wifiMode) || (S.live && S.live.net && S.live.net.wifiMode) || 'both'; }
function wifiModeLabel(m) {
  return { both: 'Auto (phone hotspot first, own hotspot as backup)', ap: 'Station hotspot only (AP)', sta: 'Phone hotspot only (STA)' }[m] || m;
}
function markWifiMode(root) {
  const m = wifiModeOf();
  (root || document).querySelectorAll('[data-wifi-mode]').forEach(b => {
    const on = b.dataset.wifiMode === m;
    b.classList.toggle('on', on);
    b.setAttribute('aria-checked', on ? 'true' : 'false');
  });
}
function modeConfirmText(mode, net, cfg) {
  const ap = 'http://192.168.4.1';
  const staIp = (net && (net.ip || net.staIp)) || (cfg && cfg.staIp) || '';
  const mdns = 'http://' + ((cfg && cfg.hostname) || 'weather') + '.local';
  const apSsid = (cfg && cfg.apSsid) || 'Sedgefield-Wind';
  const staSsid = (cfg && cfg.staSsid) || (net && net.staSsid) || 'your phone hotspot';
  if (mode === 'sta') {
    return 'Switch to phone-hotspot only?\n\nThis station\'s own hotspot turns off as soon as it has joined "' + staSsid + '" and this page will disconnect.\n\nAfterwards, stay on "' + staSsid + '" and open:\n  ' + (staIp ? ('http://' + staIp) : '(the station\'s IP, once it has joined)') + '\n  or ' + mdns + '\n\nIf "' + staSsid + '" drops for more than ~20 s, the own hotspot comes back automatically and the station keeps retrying.';
  }
  if (mode === 'ap') {
    return 'Switch to station-hotspot only?\n\nThe station will leave "' + staSsid + '". Join Wi-Fi "' + apSsid + '" and open:\n  ' + ap;
  }
  return 'Use automatic mode?\n\nThe station joins "' + staSsid + '" first and switches its own hotspot OFF once it is connected (the two are never on together). If "' + staSsid + '" is not available for ~20 s, the own hotspot "' + apSsid + '" (' + ap + ') comes back and the station keeps retrying in the background.\n\nWhen connected, open:\n  ' + (staIp ? ('http://' + staIp) : mdns);
}
async function applyWifiMode(mode, ev) {
  if (ev) ev.preventDefault();
  if (mode === wifiModeOf()) return;
  const net = (S.live && S.live.net) || {};
  if (!confirm(modeConfirmText(mode, net, S.cfg || {}))) { markWifiMode(document); return; }
  if (!await ensureAuth('Enter the admin password to change Wi-Fi mode.')) { markWifiMode(document); return; }
  try {
    const r = await jpost('/api/wifi/mode', { mode });
    if (r.error) throw new Error(r.error);
    if (S.cfg) S.cfg.wifiMode = r.mode;
    if (S.live && S.live.net) { S.live.net.wifiMode = r.mode; S.live.net.apUp = r.apUp; }
    markWifiMode(document);
    toast('Wi-Fi mode: ' + wifiModeLabel(r.mode));
    if (r.mode === 'sta') toast('Open ' + (r.staIp ? ('http://' + r.staIp) : r.mdns) + ' after this page drops');
    if (r.mode === 'ap') toast('Join the station hotspot and open http://192.168.4.1');
    setTimeout(() => pollLive().catch(() => {}), 800);
  } catch (e) {
    markWifiMode(document);
    toast('Mode change failed: ' + (/401|password/i.test(e.message) ? 'wrong admin password' : e.message));
  }
}
function renderFallbackBanner() {
  const bar = $('#fallbackBar'); if (!bar) return;
  const n = (S.live && S.live.net) || {};
  if (n.excl === 'searching') { bar.classList.remove('hide'); bar.textContent = exclText(n) + ' — it switches off by itself once the phone hotspot connects.'; }
  else { bar.classList.add('hide'); bar.textContent = ''; }
}

/* ---------------- menu ---------------- */
function buildMenu() {
  const wifiBlk = S.admin ? (`<div class="dsep"></div><div class="small muted" style="padding:4px 10px 0">Wi-Fi mode</div><div class="mode-list" id="menuWifiMode" role="radiogroup" aria-label="Wi-Fi mode">` +
    `<button type="button" role="radio" data-wifi-mode="both">Auto (phone hotspot first, own hotspot as backup)</button>` +
    `<button type="button" role="radio" data-wifi-mode="ap">Station hotspot only (AP)</button>` +
    `<button type="button" role="radio" data-wifi-mode="sta">Phone hotspot only (STA)</button></div><div class="dsep"></div>`) : '<div class="dsep"></div>';
  const items = [];
  MENU.forEach((m, i) => {
    if (m.admin && !S.admin) return;
    if (m.sep) { if (items.length && !items[items.length - 1].sep) items.push({ sep: true }); return; }
    items.push({ m, i });
  });
  while (items.length && items[items.length - 1].sep) items.pop();
  const itemHtml = items.map(it => {
    if (it.sep) return '<div class="dsep"></div>';
    const m = it.m, i = it.i;
    return (m.action ? `<button data-mi="${i}" class="${m.danger ? 'danger' : ''}" role="menuitem">` : `<a href="${m.href}" ${m.newTab ? 'target="_blank"' : ''} class="${m.danger ? 'danger' : ''}" role="menuitem">`) +
      `<svg viewBox="0 0 24 24"><path d="${m.icon || 'M5 12h14'}"/></svg>${m.label}` + (m.action ? '</button>' : '</a>');
  }).join('');
  const host = $('#dropdown'); if (!host) return;
  host.innerHTML = `<div class="dunits"><span class="small muted">Units</span><div class="seg" id="unitSeg2"><button data-u="kmh">km/h</button><button data-u="kts">kt</button><button data-u="ms">m/s</button></div></div>` + wifiBlk + itemHtml;
  $$('#dropdown [data-mi]').forEach(b => b.onclick = () => { closeMenu(); MENU[+b.dataset.mi].action(); });
  $$('#dropdown a').forEach(a => a.addEventListener('click', () => { closeMenu(); if (a.getAttribute('href') === location.hash) route(); }));
  $$('#dropdown [data-wifi-mode]').forEach(b => b.onclick = ev => { ev.stopPropagation(); applyWifiMode(b.dataset.wifiMode, ev).then(closeMenu); });
  $$('#unitSeg2 button').forEach(b => b.onclick = () => { S.units = b.dataset.u; localStorage.setItem('units', S.units); markUnits(); renderLive(); loadRecent(); if (S.page === 'history') loadHistory(); if (S.page === 'forecast' && S.wx) renderWeather(S.wx); });
  markUnits();
  markWifiMode($('#dropdown'));
  const kebab = $('#kebabBtn');
  if (kebab && !kebab._modeBound) {
    kebab._modeBound = true;
    kebab.onclick = e => { e.stopPropagation(); markWifiMode($('#dropdown')); $('#dropdown').classList.toggle('open'); };
  }
  document.addEventListener('click', e => { if (!e.target.closest('.kebab')) closeMenu(); });
  document.addEventListener('keydown', e => { if (e.key === 'Escape') closeMenu(); });
}
function closeMenu() { const d = $('#dropdown'); if (d) d.classList.remove('open'); }
async function restartStation() {
  if (!confirm('Restart the weather station now?\n\nThe hotspot drops for ~20 seconds; stored data is kept.')) return;
  try {
    const r = await withAuth(() => jpost('/api/restart', {}), 'Enter the admin password to restart the station.');
    if (r) toast('Restarting… reconnect in ~20 s');
  } catch (e) { if (e) toast('Restart failed: ' + (e.message || e)); }
}
/* ---------------- download ---------------- */
const toLocalInput = t => { const d = lt(t); return `${d.getUTCFullYear()}-${pad(d.getUTCMonth() + 1)}-${pad(d.getUTCDate())}T${pad(d.getUTCHours())}:${pad(d.getUTCMinutes())}`; };
const fromLocalInput = v => Math.floor(Date.parse(v + ':00Z') / 1000) - tzMin() * 60;
function initDownload() {
  const now = S.live ? S.live.t : Math.floor(Date.now() / 1000);
  if (!$('#dlTo').value) { $('#dlTo').value = toLocalInput(now); $('#dlFrom').value = toLocalInput(now - 7 * 86400); $('#dlUnits').value = unit(); }
  updDl();
  if (!S.hist) jget('/api/storage').then(r => { S.hist = r.hist; $('#dlCap').textContent = histCapText(S.hist); }).catch(() => {});
}
const fmtD = t => t ? new Date((t + tzMin() * 60) * 1000).toISOString().slice(0, 10) : '–';
function histCapText(h) {
  if (!h) return '';
  const lk = h.intMin || 1;
  let t = `History capacity: ~${h.minDays} days at ${lk} min`;
  t += h.oldestMin ? `, oldest record ${fmtD(h.oldestMin)}` : ', no records yet';
  t += h.minFull ? ', ring full (oldest is overwritten)' : (h.minFullAt ? `, full on ${fmtD(h.minFullAt)}` : '');
  return t + ` · hourly store ~${Math.round(h.hrDays / 365 * 10) / 10} years`;
}
function updDl() {
  const f = fromLocalInput($('#dlFrom').value), t = fromLocalInput($('#dlTo').value); if (!(t > f)) { $('#dlInfo').textContent = 'choose a valid range'; return; }
  const res = $('#dlRes').value, q = `from=${f}&to=${t}${res === 'hour' ? '&res=hour' : ''}&download=1`;
  const days = (t - f) / 86400, lk = (S.cfg && S.cfg.logIntervalMin) || 1, hourly = res === 'hour' || (res === 'auto' && days > 14 * lk);
  const tokQ = auth() ? `&auth=${encodeURIComponent(auth())}` : '';
  $('#dlCsv').href = `/api/history.csv?${q}&units=${$('#dlUnits').value}${tokQ}`; $('#dlJson').href = `/api/history?${q}${tokQ}`; ['#dlCsv','#dlJson'].forEach(id => { const a = $(id); if (a) { a.target = '_blank'; a.rel = 'noopener'; } });
  $('#dlCap').textContent = histCapText(S.hist);
  $('#dlInfo').textContent = `${days.toFixed(1)} days · ~${Math.round(days * (hourly ? 24 : 1440 / lk))} rows (${hourly ? 'hourly' : lk + '-min'})` + (res === 'min' && days > 14 * lk ? ` – ${lk}-min data only exists for ${14 * lk} days` : '');
}
/* ---------------- status ---------------- */
async function loadStatus() {
  let s; try { s = await jget('/api/status'); } catch (e) { $('#stCards').innerHTML = '<div class="note bad">Station not reachable</div>'; return; }
  const kb = v => (v / 1024).toFixed(0) + ' kB', up = v => `${Math.floor(v / 86400)}d ${Math.floor(v % 86400 / 3600)}h ${Math.floor(v % 3600 / 60)}m`;
  const card2 = (t, rows) => `<div class="card"><div class="hd"><h3>${t}</h3></div><table>${rows.map(r => `<tr><td class="muted">${r[0]}</td><td class="mono right">${r[1]}</td></tr>`).join('')}</table></div>`;
  const dot = (ok, txt) => `<span class="tag ${ok ? 'gr' : 'am'}">${txt}</span>`;
  S.hist = s.hist;
  const discCard = s => { const d = s.disc || []; if (!d.length) return ''; return `<div class="card"><div class="hd"><h3>Wi-Fi drop log (last ${d.length}, since boot)</h3></div><table><tr><td class="muted">When</td><td class="muted">Reason</td><td class="muted right">Up for</td></tr>${d.map(e => `<tr><td class="mono">${e.t ? fmtFull(e.t) + ' ' + tzLbl() : 'up ' + Math.floor(e.up / 60) + ' min'}</td><td class="mono">${e.txt} (${e.r})${e.rssi ? ' ' + e.rssi + ' dBm' : ''}</td><td class="mono right">${e.dur >= 120 ? Math.round(e.dur / 60) + ' min' : e.dur + ' s'}</td></tr>`).join('')}</table></div>`; };
  $('#stCards').innerHTML =
    card2('Sensor (WR-01)', [['Link', dot(s.link, s.link ? 'receiving' : 'NO DATA')], ['Last seen', s.age >= 0 ? s.age + ' s ago' : 'never'], ['Format', { J: 'JSON', C: 'CSV', M: 'Modbus' }[s.src] || '–'], ['Baud', s.baud], ['Frames / bad', `${s.frames} / ${s.bad}`], ['Wind vane', dot(!s.vaneFault, s.vaneFault ? 'FAULT (dir 0)' : 'ok')], ['Alarm output', s.alm ? 'active' : 'idle']]) +
    card2('Device', [['Firmware', s.fw + (s.gsmBuild ? ' + GSM' : '')], ['Built', s.built], ['Uptime', up(s.up)], ['Last reset', s.reset + (s.resetInfo ? ' – ' + hEsc(s.resetInfo) : '')], ['Free heap', `${kb(s.heap)} (max block ${kb(s.maxBlock)}, frag ${s.frag}%)`], ['CPU / flash', `${s.cpu} MHz / ${(s.flash / 1048576).toFixed(0)} MB`], ['Sketch', `${kb(s.sketch)} (OTA space ${kb(s.sketchFree)})`], ['Chip ID', s.chip]]) +
    card2('Storage & time', [['LittleFS', `${kb(s.fsUsed)} / ${kb(s.fsTotal)} (${(s.fsUsed / s.fsTotal * 100).toFixed(0)}%) – includes fixed files`], ['History capacity', s.hist ? `~${s.hist.minDays} days at ${s.hist.intMin} min (${kb(s.hist.minBytes)})` : '–'], ['Oldest record', s.hist ? (s.hist.oldestMin ? fmtD(s.hist.oldestMin) : 'none yet') : '–'], ['Minute ring full on', s.hist ? (s.hist.minFull ? 'full – oldest overwritten' : (s.hist.minFullAt ? fmtD(s.hist.minFullAt) : '–')) : '–'], ['Hourly archive', s.hist ? `~${s.hist.hrDays} days (${kb(s.hist.hrBytes)}), oldest ${fmtD(s.hist.oldestHr)}` : '–'], ['Minutes in RAM', s.minutesInRam + ' / 60 (trend only)'], ['Flash write', s.hist ? `every ~${s.hist.flushMin} min (${s.hist.pending} pending)` : '–'], ['Clock', `${fmtFull(s.t)} ${tzLbl()}`], ['Time source', dot(s.tv, s.ts)]]) +
    card2('Wi-Fi mode', [['Mode', wifiModeLabel(s.wifiMode || 'both')], ['Status', exclText({ excl: s.excl, staSsid: s.staSsid }) || '–'], ['Own hotspot', s.apUp === false ? 'off' : 'on'], ['Reconnects since boot', s.staReconnects != null ? s.staReconnects : '–'], ['Last drop', s.staDiscReasonTxt || (s.staDiscReason ? ('reason ' + s.staDiscReason) : 'none')], ['Gateway probe', s.kaMiss >= 3 ? dot(false, 'silent ×' + s.kaMiss) : dot(true, 'ok')]]) + discCard(s) +
    card2('Wi-Fi hotspot', [['SSID', s.apSsid], ['On this hotspot', s.apIp ? ('http://' + s.apIp) : '(off)'], ['mDNS', 'http://' + (s.mdns || 'weather.local')], ['Phones connected', s.clients], ['Channel', s.ch], ['MAC', s.mac]]) +
    card2('Phone hotspot / home Wi-Fi (client)', [['SSID', hEsc(s.staSsid) || '(not set)'], ['State', staStateLabel(s)], ['IP', s.staIp || '–'], ['Gateway', s.gw || '–'], ['Signal', (s.rssi != null && s.rssi !== 0) || s.sta ? (s.rssi + ' dBm') : '–'], ['Internet', s.sta ? (s.inet ? 'reachable' : 'no') : '–'], ['Reconnects', s.staReconnects != null ? s.staReconnects : '–']]) +
    card2('GSM modem', [['Firmware build', s.gsmBuild ? 'yes' : 'no (Wi-Fi only)'], ['Modem', s.ginfo || '–'], ['Network', s.gsmReg ? (s.op || 'registered') : '–'], ['Data', dot(s.gsmData, s.gsmData ? 'online' : 'offline')], ['Signal CSQ', s.gsm ? s.csq : '–']]);
  renderUrlBars();
}
/* ---------------- maintenance ---------------- */
function renderTime() {
  const st = S.live ? S.live.t + (Date.now() - (S._lt || Date.now())) / 1000 : null, ph = Date.now() / 1000;
  $('#tStation').textContent = st ? fmtFull(st) + ':' + pad(Math.floor(st % 60)) : '–'; $('#tPhone').textContent = fmtFull(ph) + ':' + pad(Math.floor(ph % 60));
  $('#tSrc').textContent = S.live ? S.live.ts : '–'; $('#tDiff').textContent = st ? (st - ph).toFixed(0) + ' s' : '–';
}
function renderAbout() {
  const C = S.cfg || {}; const k = (l, v) => `<div><small>${l}</small><b style="font-size:14px">${v}</b></div>`;
  $('#aboutKv').innerHTML = k('Firmware', C.fw || '?') + k('Build', C.gsmBuild ? 'Wi-Fi + GSM' : 'Wi-Fi') + k('Hotspot', C.apSsid || '–') + k('On hotspot', 'http://192.168.4.1') + k('mDNS', 'http://weather.local');
}
/* MD5 (RFC 1321) over an ArrayBuffer – crypto.subtle is not available on plain-http pages. */
function md5Hex(buf) {
  const K = new Int32Array(64), R = [7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21];
  for (let i = 0; i < 64; i++) K[i] = Math.floor(Math.abs(Math.sin(i + 1)) * 4294967296) | 0;
  const src = new Uint8Array(buf), n = src.length, total = ((n + 8) >>> 6) + 1 << 6;
  const m = new Uint8Array(total); m.set(src); m[n] = 0x80;
  const dv = new DataView(m.buffer); dv.setUint32(total - 8, (n * 8) >>> 0, true); dv.setUint32(total - 4, Math.floor(n / 536870912), true);
  let a0 = 0x67452301, b0 = 0xefcdab89 | 0, c0 = 0x98badcfe | 0, d0 = 0x10325476; const W = new Int32Array(16);
  for (let o = 0; o < total; o += 64) {
    for (let j = 0; j < 16; j++) W[j] = dv.getInt32(o + j * 4, true);
    let A = a0, B = b0, C = c0, D = d0;
    for (let i = 0; i < 64; i++) {
      let F, g; const r = i >> 4;
      if (r === 0) { F = (B & C) | (~B & D); g = i; } else if (r === 1) { F = (D & B) | (~D & C); g = (5 * i + 1) & 15; }
      else if (r === 2) { F = B ^ C ^ D; g = (3 * i + 5) & 15; } else { F = C ^ (B | ~D); g = (7 * i) & 15; }
      const t = D; D = C; C = B; const x = (A + F + K[i] + W[g]) | 0, sft = R[(r << 2) | (i & 3)];
      B = (B + ((x << sft) | (x >>> (32 - sft)))) | 0; A = t;
    }
    a0 = (a0 + A) | 0; b0 = (b0 + B) | 0; c0 = (c0 + C) | 0; d0 = (d0 + D) | 0;
  }
  return [a0, b0, c0, d0].map(v => { let h = ''; for (let i = 0; i < 4; i++) h += ((v >>> (i * 8)) & 255).toString(16).padStart(2, '0'); return h; }).join('');
}
const fmtKB = b => (b / 1024).toFixed(0) + ' kB';
async function loadOtaInfo() {
  if (!S.admin) return;
  try {
    const o = await jget('/api/ota'); S.ota = o;
    $('#otaTag').textContent = 'v' + o.fw;
    $('#otaInfo').innerHTML = `Running <b>v${esc(o.fw)}</b> · ${fmtKB(o.sketch)} · free OTA space <b>${fmtKB(o.max)}</b> · LittleFS ${fmtKB(o.fs)} (not touched by a firmware update)`;
  } catch (e) { $('#otaInfo').textContent = 'Could not read OTA info: ' + e.message; }
}
async function otaInspect() {
  const f = $('#otaFile').files[0], box = $('#otaFileInfo'); S.otaMd5 = ''; $('#otaMsg').textContent = ''; $('#otaMsg').className = 'small';
  if (!f) { box.hidden = true; return; }
  const buf = await f.arrayBuffer(), u8 = new Uint8Array(buf), fw = $('#otaType').value === 'firmware';
  S.otaMd5 = md5Hex(buf); S.otaMagic = u8[0];
  const max = S.ota ? (fw ? S.ota.max : S.ota.fs) : 0, fits = !max || f.size <= max;
  const magic = !fw || u8[0] === 0xE9;
  box.hidden = false;
  box.innerHTML = `<div><span class="muted">File</span><br><b>${esc(f.name)}</b></div><div><span class="muted">Size</span><br><b>${fmtKB(f.size)}</b> (${f.size.toLocaleString()} B)</div>` +
    `<div><span class="muted">Fits</span><br><b class="${fits ? 'ok' : 'bad'}">${max ? (fits ? 'yes, ' + fmtKB(max - f.size) + ' spare' : 'NO – ' + fmtKB(f.size - max) + ' too big') : '?'}</b></div>` +
    `<div style="grid-column:1/-1"><span class="muted">MD5</span><br><b class="mono" style="word-break:break-all">${S.otaMd5}</b></div>`;
  if (!magic) { $('#otaMsg').textContent = 'This is not an ' + chipName() + ' firmware image (first byte is not 0xE9).'; $('#otaMsg').className = 'small err'; }
}
async function otaUpload() {
  const f = $('#otaFile').files[0]; if (!f) { toast('Choose a .bin file'); return; }
  const type = $('#otaType').value, fw = type === 'firmware';
  if (!await ensureAuth('Enter the admin password to install firmware.')) return;
  if (!S.ota) await loadOtaInfo();
  if (!S.otaMd5) await otaInspect();
  const max = S.ota ? (fw ? S.ota.max : S.ota.fs) : 0;
  if (max && f.size > max) { toast('File is larger than the free OTA space'); return; }
  if (fw && S.otaMagic !== 0xE9) { toast('Not an ' + chipName() + ' firmware image'); return; }
  if (!fw && !confirm('Uploading littlefs.bin ERASES the stored 14-day / 2-year history. Settings in EEPROM are kept. Continue?')) return;
  if (!confirm(`Install ${f.name} (${fmtKB(f.size)}, MD5 ${S.otaMd5.slice(0, 8)}…) as ${fw ? 'firmware' : 'filesystem'}?\n\nDo not power off. The station restarts when done.`)) return;
  const msg = $('#otaMsg'), go = $('#otaGo'); go.disabled = true; msg.className = 'small'; msg.textContent = 'Uploading…';
  const fd = new FormData(); fd.append(type, f, f.name);
  const x = new XMLHttpRequest();
  x.open('POST', `/update?type=${type}&size=${f.size}&md5=${S.otaMd5}`); x.setRequestHeader('X-Auth', auth());
  x.upload.onprogress = e => { if (e.lengthComputable) { const p = e.loaded / e.total * 100; $('#otaProg').value = p; $('#otaPct').textContent = p.toFixed(0) + '%'; if (p >= 100) msg.textContent = 'Verifying MD5 and writing…'; } };
  x.onload = () => {
    let j = {}; try { j = JSON.parse(x.responseText); } catch (e) { }
    if (x.status === 200 && j.ok) { msg.className = 'small ok'; msg.textContent = `Verified (MD5 ${j.md5}). Restarting – this page reconnects by itself…`; toast('Update OK – station restarting'); otaWaitBack(S.ota && S.ota.fw); }
    else { go.disabled = false; msg.className = 'small err'; msg.textContent = 'Update failed: ' + (j.error || ('HTTP ' + x.status)) + (j.locked ? ` – locked for ${Math.ceil(j.retrySec / 60)} min` : ''); if (x.status === 401) { sessionStorage.removeItem('adminToken'); applyAdminUI(false); } }
  };
  x.onerror = () => { go.disabled = false; msg.className = 'small err'; msg.textContent = 'Upload error – connection lost.'; };
  x.send(fd);
}
function otaWaitBack(oldFw) {
  const t0 = Date.now();
  const tick = async () => {
    try { const c = await (await fetch('/api/config', { cache: 'no-store' })).json(); if (c.fw) { $('#otaMsg').textContent = `Back online: v${c.fw}${oldFw && c.fw === oldFw ? ' (same version)' : ''}.`; $('#otaGo').disabled = false; await loadCfg(); loadOtaInfo(); return; } } catch (e) { }
    if (Date.now() - t0 < 120000) setTimeout(tick, 3000); else { $('#otaMsg').textContent = 'Station not back after 2 min – reload the page.'; $('#otaGo').disabled = false; }
  };
  setTimeout(tick, 6000);
}
/* ---------------- notifications ---------------- */
function parseHHMM(v) { return String(v || '').split(/[\s,;]+/).filter(Boolean); }
function notifyErrors(b) {
  const e = [];
  if (b.nFlyTimes != null) { const t = parseHHMM(b.nFlyTimes); if (t.length > 6) e.push('Up to 6 flyability times.'); if (t.some(x => !/^([01]?\d|2[0-3]):[0-5]\d$/.test(x))) e.push('Flyability times must be HH:MM, e.g. 07:00, 12:30.'); b.nFlyTimes = t.join(', '); }
  if (b.nWindMin != null && b.nWindMax != null && b.nWindMin > b.nWindMax) e.push('Steady wind: "from" speed is above "to".');
  ['nDirFrom', 'nDirTo'].forEach(k => { if (b[k] != null && (b[k] < 0 || b[k] > 359)) e.push('Direction must be 0–359°.'); });
  if (b.ntfyUrl && !/^https?:\/\/[^\s/]+/.test(b.ntfyUrl)) e.push('ntfy server must start with https:// or http://');
  if (b.ntfyTopic && !/^[-_A-Za-z0-9]{1,64}$/.test(b.ntfyTopic)) e.push('ntfy topic: letters, digits, - and _ only.');
  if (b.nOn && !b.ntfyTopic && !(b.tgChat && (b.tgToken || (S.cfg && S.cfg.tgSet)))) e.push('Notifications are on but no ntfy topic or Telegram bot is set.');
  return e;
}
function renderNotifyState() {
  const C = S.cfg || {}, tag = $('#nState'); if (!tag) return;
  const ch = [C.ntfyTopic ? 'ntfy' : '', C.tgSet && C.tgChat ? 'Telegram' : ''].filter(Boolean);
  tag.textContent = C.nOn ? (ch.length ? 'on · ' + ch.join(' + ') : 'on · no channel') : 'off';
  tag.className = 'tag' + (C.nOn ? (ch.length ? ' gr' : ' am') : '');
  $('#tgToken').placeholder = C.tgSet ? 'set – leave blank to keep' : 'not set';
  $('#nTestOut').className = 'small muted'; $('#nTestOut').textContent = ch.length ? 'Sends to ' + ch.join(' and ') + '.' : 'Save a topic or bot first, then test.';
}
async function notifyTestSend() {
  const out = $('#nTestOut');
  try {
    const r = await withAuth(() => jpost('/api/notify/test', {}), 'Enter the admin password to send a test notification.'); if (!r) return;
    out.className = 'small muted'; out.textContent = 'Queued – sending…';
    for (let i = 0; i < 12; i++) {
      await new Promise(res => setTimeout(res, 2000));
      const st = await jget('/api/notify/status'); const L = st.last || {};
      if (L.seq === r.seq) { out.className = 'small ' + (L.ok ? 'ok' : 'err'); out.textContent = L.ok ? `Sent ✓ (ntfy ${L.ntfy || '–'}, Telegram ${L.tg || '–'})` : `Failed: ${L.err || 'error'} (ntfy ${L.ntfy}, Telegram ${L.tg})${st.online ? '' : ' – station is offline'}`; return; }
      if (!st.online) out.textContent = 'Waiting – the station has no internet right now…';
    }
    out.textContent = 'Still queued – check that the station is online.';
  } catch (e) { if (e) { out.className = 'small err'; out.textContent = e.message || String(e); } }
}
async function backupDown() {
  try {
    await withAuth(async () => {
      const r = await api('/api/config?backup=1'); const b = await r.blob(); const a = document.createElement('a'); a.href = URL.createObjectURL(b); a.download = 'weather-station-settings.json'; a.click();
    }, 'Enter the admin password to download the settings backup.');
  } catch (e) { if (e) toast('Backup failed: ' + (e.message || e)); }
}
async function backupRestore(file) {
  let j; try { j = JSON.parse(await file.text()); } catch (e) { toast('Not a valid JSON file'); return; }
  delete j.fw; delete j.gsmBuild; if (!confirm(`Restore ${Object.keys(j).length} settings from ${file.name}? The station may restart.`)) return;
  try { const r = await withAuth(() => jpost('/api/config', j), 'Enter the admin password to restore settings.'); if (r) { toast(r.reboot ? 'Restored – restarting' : 'Restored'); loadCfg(); } } catch (e) { if (e) toast('Restore failed: ' + (e.message || e)); }
}
async function clearData() {
  if ($('#clrConfirm').value !== 'DELETE') { toast('Type DELETE to confirm'); return; }
  if (!confirm('Really delete? This cannot be undone.')) return;
  try { const r = await withAuth(() => jpost('/api/clear', { what: $('#clrWhat').value, wr01: $('#clrWr').checked, confirm: 'DELETE' }), 'Enter the admin password to clear data.'); if (r) { toast('Data cleared'); $('#clrConfirm').value = ''; } }
  catch (e) { if (e) toast('Clear failed: ' + (e.message || e)); }
}
function histRows(j) {   // drops stored junk (never wipes it from the board): junk averages are removed, junk gusts/lulls are clamped
  const out = [];
  for (const a of (j.rows || [])) {
    const r = { t: a[0], s: a[1], g: a[2], l: a[3], d: a[4], r: a[5], sd: a[6] };
    if (r.s != null) {
      if (capSpd(r.s) == null) continue;
      const g = capGust(r.g, r.s); r.g = g == null ? r.s : Math.max(g, r.s);
      if (r.l != null && !(r.l >= 0 && r.l <= r.s)) r.l = Math.min(Math.max(r.l, 0) || 0, r.s);
    }
    out.push(r);
  }
  return out;
}
async function loadRecent() {   // last 3 h of station history: seeds the live trace and the Forecast vs measured averages
  try { const j = await jget('/api/history?range=3h&points=180', 10000); S.h3 = histRows(j);
    if (S.trace.length < 5) S.trace = S.h3.filter(r => r.t > j.to - 600).map(r => ({ t: r.t, s: r.s, g: r.g })).concat(S.trace);
    renderFvm(); } catch (e) { }
}

/* ---------------- history ---------------- */
let hSpd, hDir, hRain;
async function loadHistory() {
  const q = S.zoom ? `from=${Math.floor(S.zoom[0])}&to=${Math.ceil(S.zoom[1])}` : `range=${S.histRange}`;
  const csv = $('#csvLink');
  if (csv) {
    const tok = auth();
    csv.href = tok ? `/api/history.csv?${q}&units=${unit()}&download=1&auth=${encodeURIComponent(tok)}` : '#';
    csv.onclick = ev => { if (!S.admin) { ev.preventDefault(); ensureAuth('Sign in to download the history CSV.'); } };
  }
  const zr = $('#zoomReset'); if (zr) zr.disabled = !S.zoom;
  let j; try { j = await jget(`/api/history?${q}&points=${Math.min(900, Math.max(200, Math.floor(innerWidth)))}`, 20000); } catch (e) { toast('history unavailable'); return; }
  const rows = histRows(j); S.hist = rows; let cum = 0; rows.forEach(r => { cum += r.r; r.cum = cum; });
  hSpd.o.gap = j.step * 3; hDir.o.gap = j.step * 3;
  const band = flySpeedBand(); const bl = $('#hSpdBandLbl'); if (bl) bl.textContent = 'flyable ' + band.lbl;
  hSpd.set(rows, j.from, j.to); hDir.set(rows, j.from, j.to); hRain.set(rows, j.from, j.to);
  // stats
  const v = rows.filter(r => r.s != null); const avg = v.reduce((a, r) => a + r.s, 0) / (v.length || 1); const mg = v.reduce((m, r) => Math.max(m, r.g), 0);   // rows are already cleaned by histRows
  let sx = 0, sy = 0; v.forEach(r => { if (r.d >= 0) { sx += Math.sin(r.d * Math.PI / 180); sy += Math.cos(r.d * Math.PI / 180); } }); const pd = (Math.atan2(sx, sy) * 180 / Math.PI + 360) % 360;
  const C = S.cfg || {}; const inWin = d => C.dirMin <= C.dirMax ? d >= C.dirMin && d <= C.dirMax : d >= C.dirMin || d <= C.dirMax;
  const fl = v.filter(r => r.d >= 0 && inWin(r.d) && r.s * 3.6 >= C.flyMin && r.s * 3.6 <= C.flyMax && r.g * 3.6 <= C.flyGustMax).length;
  const k = (l, val, u = '') => `<div><small>${l}</small><b>${val}</b><em>${u}</em></div>`;
  $('#histStats').innerHTML = k('Avg wind', sp(avg), U[unit()].l) + k('Max gust', sp(mg), U[unit()].l) + k('Prevailing', v.length ? `${card(pd)} ${pd.toFixed(0)}°` : '–') + k('Total rain', cum.toFixed(1), 'mm') + k('Flyable', v.length ? (fl / v.length * 100).toFixed(0) : '–', '% of time');
}
/* ---------------- forecast ---------------- */
const WMO = { 0: 'Clear', 1: 'Mainly clear', 2: 'Partly cloudy', 3: 'Overcast', 45: 'Fog', 48: 'Rime fog', 51: 'Light drizzle', 53: 'Drizzle', 55: 'Heavy drizzle', 61: 'Light rain', 63: 'Rain', 65: 'Heavy rain', 66: 'Freezing rain', 71: 'Light snow', 80: 'Showers', 81: 'Heavy showers', 82: 'Violent showers', 95: 'Thunderstorm', 96: 'Thunderstorm + hail', 99: 'Severe thunderstorm' };
const WX_KEY = 'wxCache';
function wxUrl() { const C = S.cfg || { lat: -34.006, lon: 22.7939 };
  return `https://api.open-meteo.com/v1/forecast?latitude=${(+C.lat).toFixed(4)}&longitude=${(+C.lon).toFixed(4)}` +
    '&current=temperature_2m,relative_humidity_2m,wind_speed_10m,wind_direction_10m,wind_gusts_10m,weather_code,pressure_msl,cloud_cover' +
    '&hourly=temperature_2m,dew_point_2m,wind_speed_10m,wind_speed_80m,wind_direction_10m,wind_direction_80m,wind_gusts_10m,precipitation_probability,precipitation,cape,cloud_cover_low,weather_code' +
    '&daily=sunrise,sunset&past_hours=12&forecast_hours=24&forecast_days=2&wind_speed_unit=ms&timezone=Africa%2FJohannesburg'; }
const wxIso = s => Date.parse(s + ':00+02:00') / 1000;
function wxAge(t) { const m = Math.round((Date.now() / 1000 - t) / 60); return m < 2 ? 'just now' : m < 90 ? m + ' min ago' : (m / 60).toFixed(m < 600 ? 1 : 0) + ' h ago'; }
function setWx(d, t, src) {      // src: phone | cache | station
  if (S.wx && S.wxT && S.wxT > t) return;   // never replace a newer forecast with an older one
  S.wx = d; S.wxT = t; S.wxSrc = src;
  const lbl = src === 'phone' ? `via phone data · ${fmtHM(t)} ${tzLbl()}` : src === 'cache' ? `saved on this phone · ${wxAge(t)}` : `shared by station · ${wxAge(t)}`;
  S.wxLbl = lbl; const e = $('#wxSrc'); if (e) e.textContent = 'Open-Meteo forecast — ' + lbl;
  if (S.page === 'forecast') renderWeather(d); renderFvm();
}
let wxBusy = false;
async function loadWeather(force) {
  // 0) last forecast saved on this phone: instant, works with no signal at all
  if (!S.wx) { try { const c = JSON.parse(localStorage.getItem(WX_KEY) || 'null'); if (c && c.d && c.d.hourly && Date.now() / 1000 - c.t < 3 * 86400) setWx(c.d, c.t, 'cache'); } catch (e) { } }
  if (S.page === 'forecast' && S.wx) renderWeather(S.wx);
  if (wxBusy || (!force && S.wxSrc === 'phone' && Date.now() / 1000 - S.wxT < 1800)) return; wxBusy = true;
  // 1) the phone's own internet route (mobile data). CORS is allowed by Open-Meteo. Short timeout, silent failure.
  const direct = api(wxUrl(), { cache: 'no-store', mode: 'cors' }, 4000).then(r => r.json()).then(d => {
    if (!d.hourly) throw 0; const t = Math.round(Date.now() / 1000); S.internet = true; setWx(d, t, 'phone');
    try { localStorage.setItem(WX_KEY, JSON.stringify({ t, d })); } catch (e) { }
    if (!S.wxShared || force) { S.wxShared = true; jpost('/api/weather?t=' + t, d).catch(() => { }); }   // share with pilots without signal
    return true; }).catch(() => { S.internet = false; return false; });
  // 2) in parallel: whatever another phone (or the station's own Wi-Fi/GSM) left on the station
  const shared = api('/api/weather', {}, 3000).then(async r => { const d = await r.json(); const f = +r.headers.get('X-Fetched') || 0; if (d.hourly && f) setWx(d, f, 'station'); }).catch(() => { });
  const ok = await direct; await shared; wxBusy = false; markOnline();
  if (!S.wx && $('#wxBody')) $('#wxBody').innerHTML = `<div class="card offline-card"><div class="hd"><h3>Forecast unavailable</h3></div><p class="small muted">This phone couldn't reach Open-Meteo over mobile data and the station has no saved forecast. Turn mobile data on and keep the hotspot connected (see <a href="#phone">Help · phone</a>), then tap Refresh. Live station data is not affected.</p></div>`;
  if (!ok && S.wx && S.wxSrc !== 'phone' && $('#wxSrc')) $('#wxSrc').textContent = 'Open-Meteo forecast — ' + S.wxLbl + ' · no phone data right now';
}
function markOnline() { // online-only features are greyed out unless some internet route is known
  const on = !!(S.internet || (S.live && S.live.net && (S.live.net.sta || S.live.net.data)));
  document.documentElement.classList.toggle('no-inet', !on);
}
// forecast vs measured, on the live page
let cFvm = null;
function wxRows(d) { const h = d.hourly, cb = (T, Td) => T == null || Td == null ? null : Math.max(0, (T - Td) * 125) + (+(S.cfg || {}).elevation || 0);
  return h.time.map((x, i) => ({ t: wxIso(x), s: h.wind_speed_10m[i], s80: h.wind_speed_80m ? h.wind_speed_80m[i] : null, g: h.wind_gusts_10m[i], d: h.wind_direction_10m[i],
    d80: h.wind_direction_80m ? h.wind_direction_80m[i] : null, pp: h.precipitation_probability ? h.precipitation_probability[i] : null, pr: h.precipitation ? h.precipitation[i] : null,
    cape: h.cape ? h.cape[i] : null, cb: h.dew_point_2m ? cb(h.temperature_2m[i], h.dew_point_2m[i]) : null, low: h.cloud_cover_low ? h.cloud_cover_low[i] : null,
    T: h.temperature_2m[i], Td: h.dew_point_2m ? h.dew_point_2m[i] : null, wmo: h.weather_code ? h.weather_code[i] : null })); }
function wxAt(rows, t) { let best = null; for (const r of rows) if (r.t <= t + 1800) best = r; return best; }
function renderFvm() {
  if (!$('#cFvm')) return; const L = S.live, d = S.wx;
  if (!d) { $('#fvmSrc').textContent = 'forecast: none yet'; $('#fvmKv').innerHTML = '<div style="grid-column:1/-1" class="small muted">No forecast on this phone yet – it loads over mobile data when available.</div>'; return; }
  $('#fvmSrc').textContent = S.wxLbl || '';
  const rows = wxRows(d), now = L ? L.t : Date.now() / 1000, f = wxAt(rows, now) || rows[0];
  const w0 = (L && L.w) || {}, ms = capSpd(w0.s2 ?? w0.s);
  const k = (l, v, u, c) => `<div><small>${l}</small><b${c ? ` style="color:${c}"` : ''}>${v}</b><em>${u || ''}</em></div>`;
  $('#fvmKv').innerHTML = k('Measured 2-min', ms != null ? sp(ms) : '–', U[unit()].l) + k('Model 10 m', sp(f.s), U[unit()].l, 'var(--am)') + k('Model 80 m', f.s80 != null ? sp(f.s80) : '–', U[unit()].l, 'var(--gr)') +
    k('Cloud base ≈', f.cb != null ? Math.round(f.cb / 50) * 50 : '–', 'm AMSL');
  const band = flySpeedBand();
  const leg = $('#fvmLegend');
  if (leg) leg.innerHTML = `<span><i style="background:var(--cy)"></i>measured avg</span><span><i style="background:#ffb547"></i>model 10 m</span><span><i style="background:#7dffb0"></i>model 80 m</span><span><i style="background:rgba(54,227,154,.45);height:8px"></i>flyable ${band.lbl}</span>`;
  if (!cFvm) cFvm = new TChart($('#cFvm'), { gap: 5400, xTickMinPx: 56, yLabel: () => U[unit()].l, xLabel: 'Time',
    bands: () => { const b = flySpeedBand(); return [{ from: b.from, to: b.to, c: 'rgba(54,227,154,.12)' }]; },
    series: [
      { type: 'line', color: '#7dffb0', dash: [2, 3], skip: true, v: r => r.ms != null ? null : r.s80 != null ? cv(r.s80) : null },
      { type: 'line', skip: true, color: '#ffb547', w: 2, v: r => r.ms != null ? null : cv(r.s) },
      { type: 'line', skip: true, color: 'accent', w: 2.2, v: r => r.ms != null ? cv(r.ms) : null }],
    tip: r => r.ms != null ? [`measured ${sp(r.ms)} ${U[unit()].l}`] : [`model 10 m ${sp(r.s)} ${U[unit()].l}`, `80 m ${r.s80 != null ? sp(r.s80) : '–'} ${U[unit()].l}`] });
  // model hourly points from -12 h to +12 h, plus measured 10-min means from the last 3 h of station history
  const lo = now - 12 * 3600, hi = now + 12 * 3600, pts = rows.filter(r => r.t >= lo && r.t <= hi).map(r => ({ ...r }));
  const meas = []; if (S.h3 && S.h3.length) { let b = null; for (const r of S.h3) { if (r.s == null) continue; const k10 = Math.floor(r.t / 600); if (!b || b.k !== k10) { if (b) meas.push(b); b = { k: k10, t: k10 * 600 + 300, n: 0, sum: 0 }; } b.n++; b.sum += r.s; } if (b) meas.push(b); }
  const all = pts.concat(meas.map(b => ({ t: b.t, ms: b.sum / b.n }))).sort((x, y) => x.t - y.t);
  cFvm.set(all, lo, hi);
}

const FROM_LONG = ['the north', 'the north-east', 'the east', 'the south-east', 'the south', 'the south-west', 'the west', 'the north-west'];
function fromWords(d) {
  if (d == null || d < 0) return 'an unknown direction';
  return 'from ' + FROM_LONG[Math.round((((d % 360) + 360) % 360) / 45) % 8];
}
function windAspect(fromDeg, launchHdg) {
  if (fromDeg == null || launchHdg == null) return '';
  const d = ((fromDeg - launchHdg + 540) % 360) - 180;
  const a = Math.abs(d);
  if (a <= 40) return 'blowing into launch (onshore)';
  if (a >= 140) return 'blowing over the back (offshore)';
  return d > 0 ? 'a cross from the right' : 'a cross from the left';
}
function capeWords(c) {
  if (c == null) return 'CAPE is not available for this hour.';
  if (c < 200) return `${Math.round(c)} J/kg — stable air, little or no thermal activity.`;
  if (c < 1000) return `${Math.round(c)} J/kg — some thermals; expect cycles of lift and sink.`;
  if (c < 2500) return `${Math.round(c)} J/kg — strong thermals, possible showers. Stay aware of overdevelopment.`;
  return `${Math.round(c)} J/kg — storm risk. This is not a day to treat lightly.`;
}
function cloudBaseWords(cb, elev) {
  if (cb == null) return 'Cloud base could not be estimated (need temperature and dew point).';
  const agl = cb - (elev || 0);
  const amsl = Math.round(cb / 50) * 50;
  const aglR = Math.round(agl / 50) * 50;
  let mean = 'a usable ceiling';
  if (agl < 250) mean = 'very low — tight and possibly socked in';
  else if (agl < 500) mean = 'low, with limited room above launch';
  else if (agl < 1200) mean = 'a modest ceiling';
  else if (agl > 2500) mean = 'a high ceiling';
  return `Cloud base about ${amsl} m above sea level (${aglR} m above takeoff) — ${mean}. Estimated from the temperature / dew-point spread.`;
}
function flyCheck(sMs, gMs, dir, C, extra) {
  C = C || S.cfg || {};
  const u = U[unit()].l, f = U[unit()].f;
  const s = sMs == null ? null : sMs * f, g = gMs == null ? null : gMs * f;
  const inWin = dir == null || dir < 0 ? false : (C.dirMin <= C.dirMax ? dir >= C.dirMin && dir <= C.dirMax : dir >= C.dirMin || dir <= C.dirMax);
  const reasons = []; let score = 2;
  if (dir == null || dir < 0) { score = 0; reasons.push('Direction is missing, so a flyable verdict is not possible.'); }
  else if (!inWin) { score = 0; reasons.push(`Direction ${card(dir)} (${Math.round(dir)}°) is outside your ${C.dirMin}–${C.dirMax}° window.`); }
  else reasons.push(`Direction ${card(dir)} (${Math.round(dir)}°) is inside your ${C.dirMin}–${C.dirMax}° window.`);
  if (s == null) { score = Math.min(score, 1); reasons.push('Wind speed is missing.'); }
  else if (s < C.flyMin * 0.75) { score = 0; reasons.push(`Wind ${s.toFixed(0)} ${u} is well below your ${C.flyMin} ${u} minimum.`); }
  else if (s < C.flyMin) { score = Math.min(score, 1); reasons.push(`Wind ${s.toFixed(0)} ${u} is a little below your ${C.flyMin} ${u} minimum.`); }
  else if (s > C.flyMax) { score = 0; reasons.push(`Wind ${s.toFixed(0)} ${u} is above your ${C.flyMax} ${u} maximum.`); }
  else reasons.push(`Wind ${s.toFixed(0)} ${u} is within your ${C.flyMin}–${C.flyMax} ${u} limits.`);
  if (g == null) reasons.push('Gusts are missing.');
  else if (g > C.flyGustMax) { score = 0; reasons.push(`Gusts ${g.toFixed(0)} ${u} exceed your ${C.flyGustMax} ${u} limit.`); }
  else if (g > C.flyGustMax * 0.85) { score = Math.min(score, 1); reasons.push(`Gusts ${g.toFixed(0)} ${u} are close to your ${C.flyGustMax} ${u} limit.`); }
  else reasons.push(`Gusts ${g.toFixed(0)} ${u} are within your ${C.flyGustMax} ${u} limit.`);
  if (extra && extra.lull != null && s != null) {
    const spread = g != null ? g - extra.lull * f : null;
    if (spread != null && spread > C.flyGustSpread) { score = 0; reasons.push(`Gust spread ${spread.toFixed(0)} ${u} is above your ${C.flyGustSpread} ${u} limit.`); }
    else if (spread != null && spread > C.flyGustSpread * 0.8) { score = Math.min(score, 1); reasons.push(`Gust spread ${spread.toFixed(0)} ${u} is close to your ${C.flyGustSpread} ${u} limit.`); }
    else if (spread != null) reasons.push(`Gust spread ${spread.toFixed(0)} ${u} is within your ${C.flyGustSpread} ${u} limit.`);
  }
  const label = score === 2 ? 'Flyable' : score === 1 ? 'Marginal' : 'No-go';
  return { score, reasons, label, inWin };
}
function isPhoneUI() { return window.matchMedia('(max-width:820px), (pointer:coarse)').matches; }

let sheetOpener = null, sheetHideT = 0;
function closeSheet() {
  const sh = $('#detailSheet'); if (!sh || sh.hidden) return;
  sh.classList.remove('open');
  clearTimeout(sheetHideT);
  sheetHideT = setTimeout(() => { if (!sh.classList.contains('open')) sh.hidden = true; }, 280);
  if (sheetOpener) { try { sheetOpener.focus(); } catch (e) { } sheetOpener = null; }
}
function openSheet(title, html, opener) {
  const sh = $('#detailSheet'), body = $('#sheetBody'), hd = $('#sheetTitle');
  if (!sh) return;
  clearTimeout(sheetHideT);
  if (hd) hd.textContent = title || 'Details';
  body.innerHTML = html;
  sh.hidden = false;
  requestAnimationFrame(() => sh.classList.add('open'));
  sheetOpener = opener || null;
  setTimeout(() => { const c = $('#sheetClose'); if (c) c.focus(); }, 50);
}
function setDetailBox(sel, html, open, opts) {
  const box = $(sel); if (!box) return;
  box.innerHTML = html || '';
  box.hidden = !open;
  box.classList.toggle('open', !!open);
  if (open && !(opts && opts.quiet)) box.scrollIntoView({ behavior: 'smooth', block: 'nearest' });
}
function closeAllDetails() {
  S._explainKind = '';
  $$('.hcell[aria-expanded="true"], .explain[aria-expanded="true"]').forEach(el => el.setAttribute('aria-expanded', 'false'));
  setDetailBox('#wxHourDetail', '', false);
  setDetailBox('#liveDetail', '', false);
  setDetailBox('#flyDetail', '', false);
  setDetailBox('#rainDetail', '', false);
  closeSheet();
}
function hourDetailHtml(x) {
  const C = S.cfg || {}, u = U[unit()].l, elev = +C.elevation || 0;
  const fly = flyCheck(x.s, x.g, x.d, C);
  const gf = x.s > 0.3 && x.g != null ? (x.g / x.s) : null;
  const gfTxt = gf == null ? '' : gf < 1.3 ? 'smooth' : gf < 1.6 ? 'a bit punchy' : 'broken, punchy air';
  const aspect = windAspect(x.d, C.launchHeading);
  const dir80 = x.d80 != null ? `${fromWords(x.d80)} (${Math.round(x.d80)}°)` : '–';
  const pr = x.pr != null ? x.pr.toFixed(1) : '–';
  return `<p><b>${fmtHM(x.t)}</b> · ${WMO[x.wmo] || 'Forecast hour'}</p>
    <p>${arrow(x.d, speedColor(x.s))} <b>Wind at 10 m:</b> ${sp(x.s)} ${u} ${fromWords(x.d)} (${x.d != null ? Math.round(x.d) : '–'}°)${aspect ? ', ' + aspect : ''}.</p>
    <p>${x.d80 != null ? arrow(x.d80, 'var(--gr)') : ''} <b>Wind at 80 m:</b> ${x.s80 != null ? sp(x.s80) + ' ' + u : '–'} ${dir80}.</p>
    <p><b>Gusts</b> ${sp(x.g)} ${u}${gf != null ? ` (gust factor ${gf.toFixed(2)} — ${gfTxt})` : ''}.</p>
    <p><b>Rain:</b> ${pr} mm this hour, ${x.pp != null ? x.pp + '% chance' : 'chance unknown'}.</p>
    <p><b>Temperature</b> ${x.T != null ? x.T.toFixed(1) + '°C' : '–'}${x.Td != null ? `, dew point ${x.Td.toFixed(1)}°C` : ''}.</p>
    <p>${cloudBaseWords(x.cb, elev)}${x.low != null ? ` Low cloud cover ${Math.round(x.low)}%.` : ''}</p>
    <p><b>CAPE:</b> ${capeWords(x.cape)}</p>
    <p><b>Flyable?</b> <span class="verdict s${fly.score}">${fly.label}</span></p>
    <ul class="why">${fly.reasons.map(r => `<li>${r}</li>`).join('')}</ul>
    <p class="small muted">Advisory only. The pilot in command decides.</p>`;
}
function liveExplainHtml(kind) {
  const L = S.live, C = S.cfg || {}, tr = (L && L.tr) || {}, r = (L && L.r) || {}, u = U[unit()].l;
  if (kind === 'fly') {
    const W = flyWin(C);
    const fly = flyCheck(tr.a10, tr.g10, tr.d10, C, { lull: tr.l10 });
    if (tr.fly === 0 || tr.fly === 1 || tr.fly === 2) { fly.score = tr.fly; fly.label = ['No-go', 'Marginal', 'Flyable'][tr.fly]; }
    const inSheet = isPhoneUI();
    return `${inSheet ? `<p><span class="verdict s${fly.score}">${fly.label}</span> based on the ${W}-minute average, max gust, min lull and vector-mean direction versus the limits in Settings.</p>` : `<p class="small muted">${W}-minute average, max gust, min lull and vector-mean direction versus the limits in Settings.</p>`}
      <ul class="why">${fly.reasons.map(r => `<li>${r}</li>`).join('')}</ul>
      ${inSheet ? `<p class="small muted">Advisory only. Always assess conditions on launch yourself.</p>` : ''}`;
  }
  if (kind === 'rain') {
    const tip = C.rainPerTip || 0.2794;
    const last = r.last;
    const agoTip = r.lastTip > 0 && L && L.t ? (L.t - r.lastTip) : null;
    const lastTxt = (agoTip != null && agoTip >= 0 && agoTip < 3600)
      ? (agoTip < 15 ? 'The last tip was just now.' : agoTip < 60 ? `The last tip was ${agoTip} seconds ago.` : `The last tip was ${Math.round(agoTip / 60)} minutes ago.`)
      : last == null || last < 0 || last >= 65535 ? 'No tip has been recorded since the rain count was reset.' : last < 60 ? `The last tip was ${last} minutes ago.` : last < 2880 ? `The last tip was about ${(last / 60).toFixed(0)} hours ago.` : `The last tip was about ${(last / 1440).toFixed(0)} days ago.`;
    const tips = r.tips != null ? r.tips : (r.today > 0 ? Math.round(r.today / tip) : 0);
    return `<h3>Rainfall</h3>
      <p>The WR-01 reports rain from a tipping bucket (${tip} mm per tip). The totals on this card <b>only change when the bucket tips</b> — between tips they stay still, which is normal, not a frozen page. A tip also flashes the tiles and adds one to <b>tips today</b>.</p>
      <p><b>Rate</b> is an hourly equivalent from tips in the last 10 minutes, and eases down when no new tip arrives (so a single test tip will not sit at 1.6 mm/h for ten minutes). <b>Last hour</b>, <b>24 h</b> and <b>since reset</b> come from the WR-01 itself. <b>Today</b> is counted on this station since midnight SAST. 7 / 30 day figures come from stored history.</p>
      <p>Now: rate ${r.rate != null && r.rate >= 0 ? (+r.rate).toFixed(1) : '–'} mm/h, last hour ${r.h1 != null ? (+r.h1).toFixed(1) : '–'} mm, today ${r.today != null ? (+r.today).toFixed(1) : '–'} mm (${tips} tip${tips === 1 ? '' : 's'}). ${lastTxt}</p>
      <p class="small muted">A short sharp shower can raise the rate while today still looks modest. Wet grass on launch is its own decision, even if the bucket has gone quiet.</p>`;
  }
  return '';
}
function showExplain(kind, opener, title) {
  const html = kind === 'hour' ? hourDetailHtml(S.wxHours[opener && +opener.dataset.hi]) : liveExplainHtml(kind);
  if (!html) return;
  closeAllDetails();
  S._explainKind = kind;
  if (opener) opener.setAttribute('aria-expanded', 'true');
  if (kind === 'hour') {
    if (isPhoneUI()) openSheet(fmtHM(S.wxHours[+opener.dataset.hi].t) + ' forecast', html, opener);
    else setDetailBox('#wxHourDetail', html, true);
    return;
  }
  const inline = kind === 'fly' ? '#flyDetail' : kind === 'rain' ? '#rainDetail' : '#liveDetail';
  if (isPhoneUI()) openSheet(title || 'Details', html, opener);
  else setDetailBox(inline, html, true);
}
function bindDetailsOnce() {
  if (bindDetailsOnce.ok) return; bindDetailsOnce.ok = true;
  const elFrom = t => (t && t.nodeType === 1 ? t : (t && t.parentElement));
  document.addEventListener('click', e => {
    const t = elFrom(e.target); if (!t || !t.closest) return;
    const cell = t.closest('.hcell[data-hi]');
    if (cell) { e.preventDefault(); showExplain('hour', cell); return; }
    const ex = t.closest('.explain[data-explain]');
    if (ex) { e.preventDefault(); showExplain(ex.dataset.explain, ex, ex.dataset.explain === 'fly' ? 'Flyability' : ((ex.querySelector('small') || {}).textContent || 'Details')); return; }
    if (t.id === 'sheetBackdrop' || t.id === 'sheetClose' || t.closest('#sheetClose')) closeSheet();
  });
  document.addEventListener('keydown', e => {
    if (e.key === 'Escape') { closeAllDetails(); return; }
    if (e.key !== 'Enter' && e.key !== ' ') return;
    const t = elFrom(e.target); if (!t || !t.closest) return;
    const cell = t.closest('.hcell[data-hi]');
    const ex = t.closest('.explain[data-explain]');
    if (cell) { e.preventDefault(); showExplain('hour', cell); }
    else if (ex) { e.preventDefault(); showExplain(ex.dataset.explain, ex, ex.dataset.explain === 'fly' ? 'Flyability' : 'Details'); }
  });
}

function arrow(d, col) { return `<svg viewBox="-12 -12 24 24"><g transform="rotate(${d + 180})"><path d="M0 -9L5 6L0 3L-5 6Z" fill="${col}"/></g></svg>`; }
function renderWeather(d) {
  const c = d.current || {}, h = d.hourly, C = S.cfg || {};
  const iso2t = wxIso, nowT = Date.now() / 1000 - 3600;
  const inWin = x => C.dirMin <= C.dirMax ? x >= C.dirMin && x <= C.dirMax : x >= C.dirMin || x <= C.dirMax;
  let cells = ''; const rows = [];
  const X = wxRows(d);
  const u = U[unit()].l;
  S.wxHours = [];
  for (let i = 0; i < h.time.length; i++) { const t = iso2t(h.time[i]), s = h.wind_speed_10m[i], g = h.wind_gusts_10m[i], dd = h.wind_direction_10m[i]; if (t < nowT) continue; const x = X[i];
    rows.push({ t, s, g, pp: h.precipitation_probability ? h.precipitation_probability[i] : null, pr: h.precipitation[i] });
    const fly = flyCheck(s, g, dd, C);
    S.wxHours.push(x);
    const hi = S.wxHours.length - 1;
    const ok = fly.score === 2, mg = fly.score === 1;
    cells += `<button type="button" class="hcell ${ok ? 'ok' : mg ? 'mg' : ''}" data-hi="${hi}" aria-expanded="false" aria-label="Forecast for ${fmtHM(t)}, ${sp(s, 0)} ${u} from ${card(dd)}">
      <div class="htt">${fmtHM(t)}</div>${arrow(dd, speedColor(s))}
      <div class="hr"><span class="hk">wind</span><span><b>${sp(s, 0)}</b> <em>${u}</em></span></div>
      <div class="hr"><span class="hk">gust</span><span style="color:var(--vi)">${sp(g, 0)} <em>${u}</em></span></div>
      <div class="hr"><span class="hk">dir</span><span>${card(dd)}</span></div>
      <div class="hr"><span class="hk">rain</span><span style="color:var(--bl)">${x.pp != null ? x.pp + '%' : '–'}</span></div>
      <div class="hr"><span class="hk">temp</span><span>${x.T != null ? Math.round(x.T) + '°C' : '–'}</span></div>
      <div class="hr"><span class="hk">80 m</span><span style="color:var(--gr)">${x.s80 != null ? sp(x.s80, 0) + ' ' + u : '–'}</span></div>
      <div class="hr"><span class="hk">CAPE</span><span class="${x.cape > 400 ? 'warn' : ''}">${x.cape != null ? Math.round(x.cape) : '–'}</span></div>
      <div class="hr"><span class="hk">base</span><span>${x.cb != null ? (Math.round(x.cb / 50) * 50) + ' m' : '–'}</span></div>
    </button>`; }
  const sr = d.daily && d.daily.sunrise ? d.daily.sunrise[0].slice(11) : '–', ss = d.daily && d.daily.sunset ? d.daily.sunset[0].slice(11) : '–';
  $('#wxBody').innerHTML = `<div class="grid g2"><div class="card"><div class="hd"><h3>Now · ${WMO[c.weather_code] || ''}</h3></div><div class="kv">
    <div><small>Temp</small><b>${c.temperature_2m != null ? c.temperature_2m.toFixed(1) : '–'}</b><em>°C</em></div><div><small>Wind</small><b>${sp(c.wind_speed_10m)}</b><em>${U[unit()].l}</em></div>
    <div><small>Gust</small><b>${sp(c.wind_gusts_10m)}</b><em>${U[unit()].l}</em></div><div><small>From</small><b>${card(c.wind_direction_10m)}</b><em>${c.wind_direction_10m != null ? c.wind_direction_10m + '°' : ''}</em></div>
    <div><small>Humidity</small><b>${c.relative_humidity_2m ?? '–'}</b><em>%</em></div><div><small>Cloud</small><b>${c.cloud_cover ?? '–'}</b><em>%</em></div><div><small>Pressure</small><b>${c.pressure_msl ? c.pressure_msl.toFixed(0) : '–'}</b><em>hPa</em></div>
    <div><small>Sun</small><b style="font-size:14px">↑${sr} ↓${ss}</b></div></div></div>
    <div class="card"><div class="hd"><h3>Next 24 h · wind</h3><div class="legend"><span><i style="background:var(--cy)"></i>wind</span><span><i style="background:var(--vi)"></i>gust</span><span><i style="background:var(--bl)"></i>rain %</span></div></div><div class="chart-box"><canvas class="chart" id="wxChart" height="190"></canvas></div></div></div>
    <div class="card" style="margin-top:14px"><div class="hd"><h3>Hourly · green = inside your flyable limits</h3></div>
      <div class="hlegend"><b>Legend</b><span>wind = 10 m</span><span>gust = 10 m gust</span><span>dir = from</span><span>rain = chance this hour</span><span>temp = 2 m °C</span><span>80 m = wind at 80 m</span><span>CAPE = J/kg</span><span>base = cloud base m AMSL</span><span>units ${U[unit()].l}</span><span>green border = flyable · amber = marginal · tap a hour for the plain-language detail</span></div>
      <div class="hrow">${cells}</div>
      <div id="wxHourDetail" class="hdetail" hidden></div></div>
    <p class="small muted">Model forecast for the site coordinates, not a measurement. Compare with the live station. Tap any hour, or a live metric (gust factor, veer, flyability, rain), for an explanation.</p>`;
  const ch = new TChart($('#wxChart'), { series: [{ type: 'line', color: '#b48cff', v: r => cv(r.g) }, { type: 'line', color: 'accent', w: 2.2, v: r => cv(r.s) }],
    right: { color: '#4da3ff', v: r => r.pp }, tip: r => [`wind ${sp(r.s)} ${U[unit()].l}`, `gust ${sp(r.g)} ${U[unit()].l}`, `rain ${r.pp ?? '–'}% ${r.pr} mm`] });
  ch.set(rows.filter(r => r.t >= nowT));
}

/* ---------------- site ---------------- */
function dms(v, pos, neg) { const a = Math.abs(v), d = Math.floor(a), m = Math.floor((a - d) * 60), s = ((a - d) * 3600 - m * 60).toFixed(1); return `${d}°${pad(m)}'${s}"${v >= 0 ? pos : neg}`; }
function sunTimes(lat, lon, t) {
  const rad = Math.PI / 180, J = t / 86400 + 2440587.5, n = Math.round(J - 2451545 + 0.0008 - lon / 360) ;
  const Js = n - lon / 360, M = (357.5291 + 0.98560028 * Js) % 360, C = 1.9148 * Math.sin(M * rad) + 0.02 * Math.sin(2 * M * rad) + 0.0003 * Math.sin(3 * M * rad);
  const L = (M + C + 180 + 102.9372) % 360, Jt = 2451545 + Js + 0.0053 * Math.sin(M * rad) - 0.0069 * Math.sin(2 * L * rad);
  const dec = Math.asin(Math.sin(L * rad) * Math.sin(23.44 * rad)), cw = (Math.sin(-0.83 * rad) - Math.sin(lat * rad) * Math.sin(dec)) / (Math.cos(lat * rad) * Math.cos(dec));
  const w = Math.acos(Math.max(-1, Math.min(1, cw))) / rad; const toT = j => (j - 2440587.5) * 86400; return [toT(Jt - w / 360), toT(Jt + w / 360)];
}
function bearingDist(a, b, c, d) { const r = Math.PI / 180, R = 6371000, dl = (d - b) * r, p1 = a * r, p2 = c * r;
  const y = Math.sin(dl) * Math.cos(p2), x = Math.cos(p1) * Math.sin(p2) - Math.sin(p1) * Math.cos(p2) * Math.cos(dl);
  const dist = 2 * R * Math.asin(Math.sqrt(Math.sin((p2 - p1) / 2) ** 2 + Math.cos(p1) * Math.cos(p2) * Math.sin(dl / 2) ** 2)); return [(Math.atan2(y, x) / r + 360) % 360, dist]; }
function renderSite() {
  const C = S.cfg; if (!C) return; const now = S.live ? S.live.t : Date.now() / 1000; const [sr, ss] = sunTimes(C.lat, C.lon, now);
  const [lb, ld] = bearingDist(C.lat, C.lon, -34.0080, 22.7850);
  const k = (l, v) => `<div><small>${l}</small><b style="font-size:15px">${v}</b></div>`;
  $('#siteKv').innerHTML = k('Latitude', `${(+C.lat).toFixed(5)}<br><span class="muted small">${dms(C.lat, 'N', 'S')}</span>`) + k('Longitude', `${(+C.lon).toFixed(5)}<br><span class="muted small">${dms(C.lon, 'E', 'W')}</span>`) +
    k('Elevation', C.elevation + ' m') + k('Launch faces', `${C.launchHeading}° ${card(C.launchHeading)}`) + k('Wind window', `${C.dirMin}°–${C.dirMax}°`) +
    k('Sunrise / set', `${fmtHM(sr)} / ${fmtHM(ss)}`) + k('Landing field', `${ld.toFixed(0)} m @ ${lb.toFixed(0)}°`) + k('Declination', `${C.declination}°`);
  const ll = `${C.lat},${C.lon}`;
  markOnline();
  $('#mapLinks').innerHTML = `<span class="small muted inet-hint">Map links need internet – unavailable on the hotspot.</span><a class="inet" target="_blank" href="https://www.google.com/maps?q=${ll}"><button>Google Maps</button></a><a class="inet" target="_blank" href="https://www.openstreetmap.org/?mlat=${C.lat}&mlon=${C.lon}#map=15/${ll.replace(',', '/')}"><button>OpenStreetMap</button></a><a class="inet" target="_blank" href="https://www.windy.com/${C.lat}/${C.lon}?wind,${C.lat},${C.lon},12"><button>Windy</button></a>`;
  if (!siteCompass) siteCompass = new Compass($('#siteCompass'), true);
  const w = S.live && S.live.w || {}; siteCompass.update({ dir: w.d, sd: S.live && S.live.tr ? S.live.tr.sd : 0, launch: C.launchHeading, vane: C.vaneOffset, dmin: C.dirMin, dmax: C.dirMax, up: 0, t1: sp(w.s), t2: U[unit()].l, t3: '' });
  $('#orientTxt').innerHTML = `True north is up. The amber marker shows the direction the launch faces (${C.launchHeading}°), the green arc the flyable wind window, and "vane N" where the sensor's N mark points (offset ${C.vaneOffset}°). Wind arrows show where the wind comes <b>from</b>.`;
}

/* ---------------- settings ---------------- */

function hEsc(s) { return String(s == null ? '' : s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c])); }
function staStateLabel(s) {
  const st = (s && (s.staState || s.state)) || (s && s.sta ? 'connected' : 'off');
  if (st === 'connected') return '<span class="tag gr">connected</span>';
  if (st === 'waiting') return '<span class="tag am">Saved · waiting for ' + hEsc(s.staSsid || '') + '</span>';
  if (st === 'connecting') return '<span class="tag am">connecting</span>';
  if (st === 'failed') return '<span class="tag rd">failed' + (s.staErr ? ': ' + hEsc(s.staErr) : '') + '</span>';
  return '<span class="tag am">off</span>';
}
function dashUrls(n) {
  n = n || (S.live && S.live.net) || {};
  const C = S.cfg || {};
  const ap = n.apSsid || C.apSsid || 'Sedgefield-Wind';
  const apIp = n.apIp || '192.168.4.1';
  const mdns = n.mdns || ((C.hostname || 'weather') + '.local');
  const sta = n.sta && n.ip;
  return `<div class="url-row"><span class="url-k">On ${hEsc(ap)}</span><a href="http://${apIp}/">http://${apIp}</a></div>` +
    `<div class="url-row"><span class="url-k">On your phone hotspot</span>${sta ? `<a href="http://${sta}/">http://${sta}</a>` : '<span class="muted">not connected yet</span>'}</div>` +
    `<div class="url-row"><span class="url-k">Either network</span><a href="http://${mdns}/">http://${mdns}</a></div>`;
}
function renderUrlBars() {
  const html = dashUrls();
  ['#liveUrls', '#wifiUrls', '#statusUrls'].forEach(id => { const el = $(id); if (el) el.innerHTML = html; });
}
function staStatusText(n) {
  n = n || (S.live && S.live.net) || {};
  const ssid = n.staSsid || (S.cfg && S.cfg.staSsid) || '';
  const st = n.staState || (ssid ? 'waiting' : 'off');
  if (!ssid || st === 'off') return { cls: '', txt: 'No network saved.' };
  if (st === 'connected') return { cls: 'ok', txt: `Connected to ${ssid} · IP ${n.ip || '–'} · ${n.rssi} dBm · gateway ${n.gw || '–'} · internet ${n.inet ? 'reachable' : 'no'}` };
  if (st === 'connecting') return { cls: 'wait', txt: `Connecting to ${ssid}…` };
  if (st === 'waiting') return { cls: 'wait', txt: `Saved · waiting for ${ssid}` };
  if (st === 'failed') return { cls: 'bad', txt: `Failed${n.staErr ? ': ' + n.staErr : ''} (${ssid})` };
  return { cls: '', txt: ssid };
}
function renderStaStatus() {
  const el = $('#staStatus'); if (!el) return;
  const { cls, txt } = staStatusText();
  el.className = 'sta-status' + (cls ? ' ' + cls : '');
  el.textContent = txt;
  const ex = $('#wifiExcl'); if (ex) ex.innerHTML = exclText((S.live && S.live.net) || {});
}
function rssiBars(rssi) {
  const n = rssi >= -60 ? 4 : rssi >= -70 ? 3 : rssi >= -80 ? 2 : 1;
  return `<span class="bars" title="${rssi} dBm">${[1, 2, 3, 4].map(i => `<i class="${i <= n ? 'on' : ''}"></i>`).join('')}</span>`;
}
let scanTimer = null;
async function wifiScan(start) {
  const msg = $('#wifiScanMsg'), list = $('#wifiScanList');
  if (!msg || !list) return;
  try {
    const r = await jget('/api/wifi/scan' + (start ? '?refresh=1' : ''));
    if (r.state === 'scanning') {
      msg.textContent = 'Scanning…'; list.hidden = false;
      clearTimeout(scanTimer); scanTimer = setTimeout(() => wifiScan(false), 700);
      return;
    }
    if (r.state === 'failed') { msg.textContent = 'Scan failed – try again.'; return; }
    const nets = r.networks || [];
    msg.textContent = nets.length ? `${nets.length} network(s) · 2.4 GHz only (5 GHz will not appear)` : (r.note || 'No networks found. You can type the SSID below.');
    list.hidden = false;
    list.innerHTML = nets.length ? nets.map(n => {
      const name = n.hidden || !n.ssid ? '(hidden network)' : hEsc(n.ssid);
      return `<button type="button" class="scan-row" data-ssid="${hEsc(n.ssid || '')}">${rssiBars(n.rssi)}<span class="ssid">${name}</span><span class="meta">ch ${n.ch}${n.enc ? ' · 🔒' : ''} · ${n.rssi} dBm</span></button>`;
    }).join('') : '<div class="small muted">Nothing heard. Type the SSID below — useful for hidden networks or when pre-configuring off-site.</div>';
    list.querySelectorAll('.scan-row').forEach(b => b.onclick = () => { $('#staSsidIn').value = b.dataset.ssid; $('#staPassIn').focus(); });
  } catch (e) { msg.textContent = 'Scan failed: ' + e.message; }
}
async function staJoin(saveOnly) {
  const ssid = ($('#staSsidIn').value || '').trim();
  const pass = $('#staPassIn').value;
  const err = $('#staErr');
  if (!ssid) { err.textContent = 'Enter or pick an SSID first.'; err.classList.remove('hide'); return; }
  if (pass && (pass.length < 8 || pass.length > 63)) { err.textContent = 'Password must be 8–63 characters (or empty for an open network / to keep the saved password).'; err.classList.remove('hide'); return; }
  err.classList.add('hide');
  try {
    if (!await ensureAuth('Enter the admin password to save Wi-Fi settings.')) return;
    await jpost('/api/wifi/sta', { ssid, pass, saveOnly });
    if (S.cfg) S.cfg.staSsid = ssid;
    if (S.live && S.live.net) { S.live.net.staSsid = ssid; S.live.net.staState = saveOnly ? 'waiting' : 'connecting'; S.live.net.staErr = ''; }
    renderStaStatus(); renderUrlBars();
    toast(saveOnly ? `Saved · waiting for ${ssid}` : `Connecting to ${ssid}…`);
  } catch (e) {
    err.textContent = /401|password/i.test(e.message) ? 'Wrong admin password.' : e.message;
    err.classList.remove('hide');
  }
}
async function staForget() {
  if (!confirm('Forget the saved phone-hotspot / home Wi-Fi credentials? The station hotspot stays up.')) return;
  try {
    if (!await ensureAuth('Enter the admin password to forget the saved network.')) return;
    await jpost('/api/wifi/forget', {});
    if (S.cfg) S.cfg.staSsid = '';
    if (S.live && S.live.net) { S.live.net.staSsid = ''; S.live.net.staState = 'off'; S.live.net.sta = false; S.live.net.ip = ''; }
    $('#staSsidIn').value = ''; $('#staPassIn').value = '';
    renderStaStatus(); renderUrlBars(); toast('Forgotten');
  } catch (e) { toast('Forget failed: ' + (e.message === '401' ? 'admin password' : e.message)); }
}

/* ---------------- collapsible Settings / Maintenance cards ---------------- */
function foldKeyOf(card) {
  if (card.id) return card.id;
  const t = ((card.querySelector('.hd h3, .fold-btn h3') || {}).textContent || '').toLowerCase();
  return t.replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '') || 'card';
}
function foldLoad(store) {
  try { const v = JSON.parse(localStorage.getItem(store) || 'null'); if (v && typeof v === 'object') return v; } catch (e) {}
  return null;
}
function foldSave(store, map) { try { localStorage.setItem(store, JSON.stringify(map)); } catch (e) {} }
function setFoldOpen(card, open, persist) {
  if (!card || !card.classList.contains('fold')) return;
  card.classList.toggle('is-open', !!open);
  const btn = card.querySelector('.fold-btn');
  if (btn) btn.setAttribute('aria-expanded', open ? 'true' : 'false');
  if (persist && card.dataset.foldStore) {
    const map = foldLoad(card.dataset.foldStore) || {};
    map[card.dataset.foldKey] = !!open;
    foldSave(card.dataset.foldStore, map);
  }
}
function openFoldTarget(el) {
  const card = el && (el.classList.contains('fold') ? el : el.closest && el.closest('.fold'));
  if (card) setFoldOpen(card, true, true);
}
function initFoldPage(sel, store) {
  const root = $(sel); if (!root) return;
  const cards = [...root.querySelectorAll('.card')].filter(c => c.querySelector(':scope > .hd h3') && !c.classList.contains('fold'));
  const saved = foldLoad(store);
  cards.forEach((card, i) => {
    const hd = card.querySelector(':scope > .hd');
    const key = foldKeyOf(card);
    if (!card.id) card.id = key;
    card.dataset.foldKey = key;
    card.dataset.foldStore = store;
    card.classList.add('fold');
    const body = document.createElement('div');
    body.className = 'fold-body';
    body.id = 'fold-body-' + key;
    body.setAttribute('role', 'region');
    const inner = document.createElement('div');
    inner.className = 'fold-inner';
    while (hd.nextSibling) inner.appendChild(hd.nextSibling);
    body.appendChild(inner);
    card.appendChild(body);
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'hd fold-btn';
    btn.id = 'fold-btn-' + key;
    btn.setAttribute('aria-controls', body.id);
    body.setAttribute('aria-labelledby', btn.id);
    while (hd.firstChild) btn.appendChild(hd.firstChild);
    btn.insertAdjacentHTML('beforeend', '<svg class="fold-chevron" viewBox="0 0 24 24" aria-hidden="true"><path d="M6 9l6 6 6-6" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg>');
    hd.replaceWith(btn);
    btn.addEventListener('click', () => setFoldOpen(card, !card.classList.contains('is-open'), true));
    setFoldOpen(card, saved ? !!saved[key] : i === 0, false);
  });
  const ph = root.querySelector('.ph');
  if (ph && !root.querySelector('.fold-toolbar')) {
    const bar = document.createElement('div');
    bar.className = 'fold-toolbar';
    bar.innerHTML = '<button type="button" class="ghost fold-all" data-fold="1">Expand all</button><span class="fold-sep">·</span><button type="button" class="ghost fold-all" data-fold="0">Collapse all</button>';
    ph.appendChild(bar);
    bar.addEventListener('click', ev => {
      const b = ev.target.closest('[data-fold]'); if (!b) return;
      const open = b.dataset.fold === '1';
      const map = {};
      root.querySelectorAll('.card.fold').forEach(c => { setFoldOpen(c, open, false); map[c.dataset.foldKey] = open; });
      foldSave(store, map);
    });
  }
}
function initFold() {
  initFoldPage('#pg-settings', 'fold-settings');
  initFoldPage('#pg-tools', 'fold-tools');
}

function fillSettings() {
  const C = S.cfg; if (!C) return;
  applyWinLabels();
  $$('[data-k]').forEach(i => { const k = i.dataset.k; if (i.type === 'password') { i.value = ''; return; } if (i.type === 'checkbox') i.checked = !!C[k]; else if (C[k] != null) i.value = C[k]; });
  if ($('#staSsidIn')) $('#staSsidIn').value = C.staSsid || '';
  markWifiMode(document);
  renderUrlBars(); renderStaStatus(); renderNotifyState();
  $('#fwInfo').textContent = `Firmware ${C.fw}${C.gsmBuild ? ' (GSM build)' : ''}`; $('#gsmBuildNote').textContent = C.gsmBuild ? 'This firmware includes the modem driver.' : 'This firmware was built without GSM. Flash the nodemcu_gsm build to use a modem.';
  api('/api/storage').then(r => r.json()).then(s => { $('#fwInfo').textContent += ` · storage ${(s.used / 1024).toFixed(0)} / ${(s.total / 1024).toFixed(0)} kB`; }).catch(() => {});
}
async function saveSettings() {
  const b = { accent: currentAccentId() }; $$('[data-k]').forEach(i => { const k = i.dataset.k; if (k in b && i.type !== 'password') return; if (i.type === 'password') { if (i.value) b[k] = i.value; return; } b[k] = i.type === 'checkbox' ? i.checked : (i.type === 'number' || ['wrBaud', 'gsmBaud', 'logIntervalMin', 'flyAvgMin', 'nWindWin'].includes(k) ? inputNum(i) : i.value); });
  const C = S.cfg || {}, errs = [];
  b.apSsid = (b.apSsid || '').trim();
  delete b.staSsid; delete b.staPass;  // STA is saved via Connect / Save only, not this form
  if (b.apSsid.length < 1 || b.apSsid.length > 32) errs.push('Hotspot name must be 1–32 characters.');
  if (b.apPass != null && (b.apPass.length < 8 || b.apPass.length > 63)) errs.push('Hotspot password must be 8–63 characters (WPA2).');
  if (b.apPass != null && b.apPass !== $('#apPass2').value) errs.push('Hotspot passwords do not match.');
  if (b.adminPass != null && b.adminPass.length < 4) errs.push('Admin password must be at least 4 characters.');
  const nErr = notifyErrors(b);
  if (nErr.length) { $('#nTestOut').textContent = nErr.join(' '); $('#nTestOut').className = 'small err'; toast('Not saved – check Notifications'); $('#notifyCard').scrollIntoView({ block: 'center', behavior: 'smooth' }); return; }
  if (errs.length) { $('#wifiErr').textContent = errs.join(' '); $('#wifiErr').classList.remove('hide'); toast('Not saved – check Wi-Fi fields'); return; }
  $('#wifiErr').classList.add('hide');
  const wifiChanged = b.apSsid !== C.apSsid || b.apPass != null || b.apChannel !== C.apChannel || b.hostname !== C.hostname || b.adminPass != null;
  if (wifiChanged && !confirm(`Save hotspot changes and restart the station?\n\nHotspot: "${b.apSsid}"${b.apPass != null ? ' with the NEW password' : ' (password unchanged)'}\n\nYour phone will disconnect. Re-join "${b.apSsid}" and open 192.168.4.1.\nForgot it later? Hold the FLASH button 6 s to restore defaults.`)) return;
  if (!await ensureAuth('Enter the admin password to save your changes.')) return;
  try { const r = await jpost('/api/config', b); if (r.error) throw new Error(r.error);
    if (r.reboot) { toast(`Saved – restarting. Re-join "${r.apSsid}"`); $('#wifiErr').textContent = `Saved. The station is restarting; join Wi-Fi "${r.apSsid}" again and reload http://192.168.4.1`; $('#wifiErr').classList.remove('hide'); }
    else { toast('Saved'); await loadCfg(); } }
  catch (e) { toast('Save failed: ' + (/401|password/i.test(e.message) ? 'wrong admin password' : e.message)); }
}
async function wrSend(cmds) { if (!await ensureAuth('Enter the admin password to talk to the WR-01.')) return; $('#wrOut').textContent = '…'; try { const r = await jpost('/api/wr01', Array.isArray(cmds) ? { cmds } : { cmd: cmds }, 15000);
  $('#wrOut').textContent = r.replies.map(x => `> ${x.cmd}\n${x.reply.trim() || '(no reply)'}`).join('\n'); } catch (e) { $('#wrOut').textContent = 'Error: ' + (e.message === '401' ? 'admin password required' : e.message); } }

/* ---------------- boot ---------------- */
/* Board-aware wiring page: ESP32-C3 / C6 firmware reports its board and WR-01 pins in /api/config. */
function chipName() { return (S.cfg && S.cfg.chip) || 'ESP8266'; }
function applyBoard() {
  const C = S.cfg || {}; if (!C.board || C.board === 'esp8266') return;
  const pg = $('#pg-wiring'); if (!pg || pg.dataset.board === C.board) return; pg.dataset.board = C.board;
  const sh = s => String(s || '').replace('GPIO', 'G');
  $$('#lh text').forEach(t => { const m = { D5: sh(C.pinRx), D6: sh(C.pinTx), D7: sh(C.pinAlm) }[t.textContent]; if (m) t.textContent = m; });
  const map = [['D5 / GPIO14', C.pinRx], ['D6 / GPIO12', C.pinTx], ['D7 / GPIO13', C.pinAlm], ['ALM → D7', 'ALM → ' + C.pinAlm],
    ['ESP8266 NodeMCU', C.chip + ' board'], ['V+ ← NodeMCU Vin', 'V+ ← 5V pin'], ['V+ ← Vin', 'V+ ← 5V'], ['NodeMCU pin', C.chip + ' pin'],
    ['CH9102 · ESP8266', 'pins as GPIO numbers'], ['NodeMCU', C.chip], ['ESP-12', C.chip], ['SoftwareSerial RX', 'UART1 RX'], ['Vin (5 V)', '5V'], ['Vin carries USB 5 V', '5V carries USB 5 V'], ['into Vin', 'into 5V']];
  const walk = n => { if (n.nodeType === 3) { let t = n.nodeValue; for (const [a, b] of map) t = t.split(a).join(b); n.nodeValue = t; } else n.childNodes.forEach(walk); };
  walk(pg);
  $$('#pg-wiring svg text').forEach(t => { if (t.textContent === 'Vin') t.textContent = '5V'; });
  const fc = $('#fwCmd'); if (fc) fc.textContent = fc.textContent.replace('--chip esp8266', '--chip ' + C.board).replace('firmware-gsm.bin', 'firmware-' + C.board + '.bin').replace('write_flash 0x0', 'write_flash 0x10000');
}
async function loadCfg() {
  try { S.cfg = await jget('/api/config'); } catch (e) { S.cfg = S.cfg || { units: 'kmh', tzOffsetMin: 120, launchHeading: 245, vaneOffset: 0, dirMin: 113, dirMax: 247, lat: -34.006, lon: 22.7939, siteName: 'Sedgefield', flyMin: 12, flyMax: 30, flyGustMax: 35, flyAvgMin: 20 }; }
  const C = S.cfg; $('#siteName').textContent = C.siteName || 'Weather station'; $$('.siteN').forEach(e => e.textContent = C.siteName); $('#phSsid').textContent = C.apSsid || 'Sedgefield-Wind'; applyBoard();
  $('#navFoot').textContent = `fw ${C.fw || '?'} · ${C.gsmBuild ? 'GSM' : 'Wi-Fi'}`; markUnits();
  if (!localStorage.getItem('accent') && C.accent) applyAccent(C.accent, false); else applyAccent(currentAccentId(), false);
  MapS.tilesKey = ''; if ($('#siteMap')) renderMapTiles();
}
function markUnits() { $$('#unitSeg button, #unitSeg2 button').forEach(b => b.classList.toggle('on', b.dataset.u === unit())); $$('.uLbl').forEach(e => e.textContent = U[unit()].l); }
function applyTheme(t, animate) {
  const root = document.documentElement;
  if (animate) { root.classList.add('theming'); setTimeout(() => root.classList.remove('theming'), 600); }
  root.dataset.theme = t; root.style.colorScheme = t; localStorage.setItem('theme', t); $('#themeBtn').classList.toggle('night', t === 'dark');
  $('meta[name=theme-color]').setAttribute('content', t === 'dark' ? '#1e2636' : '#eef3f9');
  applyAccent(currentAccentId(), false);
}
function rebuildVisuals() {
  $('#compass').innerHTML = ''; compass = new Compass($('#compass'));
  if (siteCompass) { $('#siteCompass').innerHTML = ''; siteCompass = null; }
  renderLive(); [cLive, hSpd, hDir, hRain].forEach(c => c && c.draw()); if (cFvm) cFvm.draw();
  if (S.page === 'site') renderSite(); if (S.page === 'forecast' && S.wx) renderWeather(S.wx);
  renderMapOverlay();
}
function init() {
  bindDetailsOnce();
  bindAuthModal();
  initFold();
  buildMenu();
  setTimeout(() => loadWeather(), 1500);           // phone-side forecast, after the live data is up
  setInterval(() => { if (!document.hidden) loadWeather(); }, 15 * 60000);
  applyTheme(localStorage.getItem('theme') || 'dark');
  buildSwatches($('#swatches'), true); initMap();
  $('#themeBtn').onclick = () => { applyTheme(document.documentElement.dataset.theme === 'dark' ? 'light' : 'dark', true); setTimeout(rebuildVisuals, 30); };
  compass = new Compass($('#compass'));
  const spdTip = r => [`avg ${sp(r.s)} ${U[unit()].l}`, `gust ${sp(r.g)} ${U[unit()].l}`, `lull ${sp(r.l)} ${U[unit()].l}`, `dir ${card(r.d)} ${r.d >= 0 ? r.d + '°' : ''}`];
  cLive = new TChart($('#cLive'), { series: [{ type: 'line', color: '#b48cff', w: 1.2, v: r => cv(r.g) }, { type: 'line', color: 'accent', w: 2, v: r => cv(r.s) }], gap: 20, yLabel: () => U[unit()].l, xLabel: 'Time', tip: r => [`${sp(r.s)} ${U[unit()].l}`, `gust ${sp(r.g)} ${U[unit()].l}`] });
  const dirOpts = (zoom, view) => ({ yMax: 360, yTicks: [0, 90, 180, 270, 360], yFmt: v => ({ 0: 'N', 90: 'E', 180: 'S', 270: 'W', 360: 'N' })[v],
    series: [{ type: 'dots', r: 3.6, v: r => r.d, colorFn: r => speedColor(r.s) }], tip: spdTip, onZoom: zoom, onView: view,
    bands: () => { const C = S.cfg; if (!C) return []; const c = 'rgba(54,227,154,.07)'; return C.dirMin <= C.dirMax ? [{ from: C.dirMin, to: C.dirMax, c }] : [{ from: C.dirMin, to: 360, c }, { from: 0, to: C.dirMax, c }]; } });
  const zoom = (a, b) => { S.zoom = [a, b]; loadHistory(); };
  const applyView = (a, b) => {          // pinch / pan: redraw immediately, refetch a moment later for finer points
    if (!(b > a)) return;
    if (b - a < 120) { const m = (a + b) / 2; a = m - 60; b = m + 60; }
    S.zoom = [a, b];
    const zr = $('#zoomReset'); if (zr) zr.disabled = false;
    if (S.hist) { hSpd.set(S.hist, a, b); hDir.set(S.hist, a, b); if (hRain) hRain.set(S.hist, a, b); }
    clearTimeout(S._zoomTimer); S._zoomTimer = setTimeout(() => loadHistory(), 320);
  };
  hSpd = new TChart($('#hSpd'), { series: [{ type: 'band', color: 'accent:0.16', v: r => cv(r.l), v2: r => cv(r.g) }, { type: 'line', color: '#b48cff', w: 1, v: r => cv(r.g) }, { type: 'line', color: 'accent', w: 2, v: r => cv(r.s) }],
    tip: spdTip, onZoom: zoom, onView: applyView, bands: () => { const b = flySpeedBand(); return [{ from: b.from, to: b.to, c: 'rgba(54,227,154,.12)' }]; } });
  hDir = new TChart($('#hDir'), dirOpts(zoom, applyView));
  hRain = new TChart($('#hRain'), { series: [{ type: 'bar', color: '#4da3ff', v: r => r.r }], right: { color: '#36e39a', v: r => r.cum }, yFmt: v => v, tip: r => [`rain ${r.r.toFixed(2)} mm`, `cumulative ${r.cum.toFixed(1)} mm`], onZoom: zoom });
  $('#menuBtn').onclick = () => $('#nav').classList.toggle('open');
  $$('#unitSeg button, #unitSeg2 button').forEach(b => b.onclick = () => { S.units = b.dataset.u; localStorage.setItem('units', S.units); markUnits(); renderLive(); loadRecent(); if (S.page === 'history') loadHistory(); if (S.page === 'forecast' && S.wx) renderWeather(S.wx); });
  $$('#rangeSeg button').forEach(b => b.onclick = () => { S.histRange = b.dataset.r; S.zoom = null; $$('#rangeSeg button').forEach(x => x.classList.toggle('on', x === b)); loadHistory(); });
  $('#zoomReset').onclick = () => { S.zoom = null; loadHistory(); };
  $('#wxRefresh').onclick = () => loadWeather(true);
  $('#saveCfg').onclick = saveSettings; $('#saveWifi').onclick = saveSettings;
  $('#showPw').onchange = e => $$('#wifiCard input[type=password], #wifiCard input.pw').forEach(i => { i.type = e.target.checked ? 'text' : 'password'; i.classList.add('pw'); });
  $$('#wifiModeList [data-wifi-mode]').forEach(b => b.onclick = ev => applyWifiMode(b.dataset.wifiMode, ev));
  // Never let an in-app link replace the dashboard (that is what produced the browser timeout page).
  document.addEventListener('click', e => {
    const a = e.target.closest && e.target.closest('a');
    if (!a) return;
    const href = a.getAttribute('href') || '';
    if (a.target === '_blank' || a.hasAttribute('download')) return;
    if (!href || href.startsWith('#') || href.startsWith('mailto:') || href.startsWith('javascript:')) return;
    if (href.startsWith('/api/') || href.startsWith('/firmware/')) { a.target = '_blank'; a.rel = 'noopener'; return; }
    if (href.startsWith('/') && !href.startsWith('//')) {
      e.preventDefault();
      if (href === '/viewer.htm' || href.startsWith('/viewer')) { window.open(href, '_blank', 'noopener'); return; }
      // stay in the SPA
    }
  });
  document.addEventListener('submit', e => { if (!e.target.closest('#otaCard')) e.preventDefault(); });
  if ($('#wifiScanBtn')) $('#wifiScanBtn').onclick = () => wifiScan(true);
  if ($('#staConnect')) $('#staConnect').onclick = () => staJoin(false);
  if ($('#staSaveOnly')) $('#staSaveOnly').onclick = () => staJoin(true);
  if ($('#staForget')) $('#staForget').onclick = staForget;
  if ($('#staPassEye')) $('#staPassEye').onclick = () => {
    const i = $('#staPassIn'); const show = i.type === 'password';
    i.type = show ? 'text' : 'password'; $('#staPassEye').textContent = show ? 'Hide' : 'Show';
  };
  $('#rebootBtn').onclick = restartStation;
  $$('.wrp').forEach(b => b.onclick = () => wrSend(JSON.parse(b.dataset.c)));
  $('#wrSend').onclick = () => wrSend($('#wrCmd').value.trim());
  $('#magIn').oninput = () => { const v = inputNum($('#magIn'), 0) + inputNum($('[data-k=declination]'), 0); $('#magOut').textContent = (((v % 360) + 360) % 360).toFixed(1); };
  $('#magUse').onclick = () => { $('[data-k=vaneOffset]').value = $('#magOut').textContent; toast('Offset set – press Save'); };
  $('#obsUse').onclick = () => { const raw = S.live && S.live.w ? S.live.w.draw : null; if (!(raw > 0)) { toast('No raw vane reading'); return; } const off = (((inputNum($('#obsDir'), 0) - raw) % 360) + 360) % 360; $('[data-k=vaneOffset]').value = off.toFixed(0); toast(`Offset ${off.toFixed(0)}° – press Save`); };
  $('#apnPreset').onchange = e => { if (e.target.value) { $('[data-k=apn]').value = 'internet'; $('[data-k=apnUser]').value = ''; } };
  $('#wuPreset').onclick = () => { $('[data-k=upUrl]').value = 'http://weatherstation.wunderground.com/weatherstation/updateweatherstation.php?ID=YOUR_ID&PASSWORD=YOUR_KEY&dateutc=now&winddir={dir}&windspeedmph={wind_mph}&windgustmph={gust_mph}&rainin={rain_1h_in}&dailyrainin={rain_today_in}&action=updateraw'; $('[data-k=upEnabled]').checked = true; };
  setInterval(() => { const t = S.live ? S.live.t + (Date.now() - (S._lt || Date.now())) / 1000 : Date.now() / 1000; const d = lt(t); $('#clock').textContent = `${pad(d.getUTCHours())}:${pad(d.getUTCMinutes())}:${pad(d.getUTCSeconds())} ${tzLbl()}`; }, 1000);
  $$('#dlPreset button').forEach(b => b.onclick = () => { $$('#dlPreset button').forEach(x => x.classList.toggle('on', x === b)); const now = S.live ? S.live.t : Date.now() / 1000;
    $('#dlTo').value = toLocalInput(now); $('#dlFrom').value = toLocalInput(b.dataset.r === 'all' ? now - 2 * 366 * 86400 : now - b.dataset.r * 86400); updDl(); });
  ['dlFrom', 'dlTo', 'dlRes', 'dlUnits'].forEach(id => $('#' + id).onchange = updDl);
  $('#stRefresh').onclick = loadStatus; setInterval(() => { if (S.page === 'status') loadStatus(); if (S.page === 'tools') renderTime(); }, 5000);
  $('#faultBtn').onclick = async () => { if (!await ensureAuth('Enter the admin password to query the WR-01.')) return; $('#faultOut').textContent = '…'; try { const r = await jpost('/api/wr01', { cmds: ['?1', '?2', '?5', '?6'] }, 15000);
    const v = c => (r.replies.find(x => x.cmd === c) || {}).reply || ''; const bits = n => { n = parseInt(n); if (isNaN(n)) return '(no reply)'; return n === 0 ? 'none' : [n & 1 ? 'WIND VANE' : '', n & 2 ? 'ANEMOMETER' : ''].filter(Boolean).join(' + '); };
    $('#faultOut').textContent = `Device type (22354 = WR-01): ${v('?1').trim()}\nFirmware: ${v('?2').trim()}\nFaults since last read: ${bits(v('?5'))}\nFaults active now: ${bits(v('?6'))}`; } catch (e) { $('#faultOut').textContent = 'Error: ' + (e.message || e); } };
  $('#tSync').onclick = async () => { try { const r = await withAuth(() => jpost('/api/time', { t: Math.floor(Date.now() / 1000), force: true }), 'Enter the admin password to set the clock.'); if (r) { toast(r.used ? 'Station clock set from this phone' : 'Not set'); await pollLive(); renderTime(); } } catch (e) { if (e) toast('Failed: ' + (e.message || e)); } };
  $('#otaGo').onclick = otaUpload; $('#otaFile').onchange = otaInspect; $('#otaType').onchange = otaInspect; $('#nTest').onclick = notifyTestSend; $('#bkDown').onclick = backupDown; $('#bkFile').onchange = e => e.target.files[0] && backupRestore(e.target.files[0]); $('#clrGo').onclick = clearData;
  $$('[data-k=vaneOffset]').forEach(i => i.addEventListener('input', () => $$('[data-k=vaneOffset]').forEach(o => { if (o !== i) o.value = i.value; })));
  window.addEventListener('hashchange', route);
  loadCfg().then(async () => { await restoreSession(); applyAdminUI(!!auth() && S.admin); route(); pollLive(); startStream(); setInterval(() => { if (S.sseT && Date.now() - S.sseT < 4000) return; S._lt = Date.now(); pollLive(); }, 2000); setInterval(() => { if (S.page === 'live') loadRecent(); }, 60000); });
}

/* ---------------- accent ---------------- */
const ACCENTS = [
  { id: 'cyan',   label: 'Cyan',   dark: '#3ad6ff', light: '#0a8fc0' },
  { id: 'blue',   label: 'Blue',   dark: '#4da3ff', light: '#1558c0' },
  { id: 'green',  label: 'Green',  dark: '#36e39a', light: '#0c8f58' },
  { id: 'amber',  label: 'Amber',  dark: '#ffc046', light: '#b67900' },
  { id: 'orange', label: 'Orange', dark: '#ff7a3d', light: '#c44b10' },
  { id: 'violet', label: 'Violet', dark: '#b48cff', light: '#6b3ec9' }
];
function hexRgb(h) { h = String(h || '').replace('#', ''); if (h.length === 3) h = h[0]+h[0]+h[1]+h[1]+h[2]+h[2]; return [parseInt(h.slice(0,2),16)||0, parseInt(h.slice(2,4),16)||0, parseInt(h.slice(4,6),16)||0]; }
function relLum(rgb) { const f = v => { v /= 255; return v <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4); }; return 0.2126 * f(rgb[0]) + 0.7152 * f(rgb[1]) + 0.0722 * f(rgb[2]); }
function onAccent(hex) { return relLum(hexRgb(hex)) > 0.45 ? '#062028' : '#ffffff'; }
function currentAccentId() { return localStorage.getItem('accent') || (S.cfg && S.cfg.accent) || 'cyan'; }
function applyAccent(id, saveLocal) {
  if (typeof applyAccent._lock === 'undefined') applyAccent._lock = false;
  let dark, light, custom = typeof id === 'string' && id.charAt(0) === '#';
  if (custom) { dark = light = id; id = 'custom'; }
  else { const a = ACCENTS.find(x => x.id === id) || ACCENTS[0]; id = a.id; dark = a.dark; light = a.light; }
  const theme = document.documentElement.dataset.theme || 'dark';
  const hex = theme === 'light' ? light : dark, rgb = hexRgb(hex).join(','), on = onAccent(hex);
  const st = document.documentElement.style;
  st.setProperty('--cy', hex); st.setProperty('--cy-rgb', rgb); st.setProperty('--on-cy', on);
  st.setProperty('--glow', `rgba(${rgb},${theme === 'light' ? .16 : .18})`);
  st.setProperty('--hud', `rgba(${rgb},${theme === 'light' ? .07 : .035})`);
  st.setProperty('--cross', `rgba(${rgb},${theme === 'light' ? .75 : .7})`);
  st.setProperty('--sel', `rgba(${rgb},${theme === 'light' ? .16 : .14})`);
  try {
    localStorage.setItem('accent-hex-dark', dark); localStorage.setItem('accent-hex-light', light);
    localStorage.setItem('accent-rgb-dark', hexRgb(dark).join(',')); localStorage.setItem('accent-rgb-light', hexRgb(light).join(','));
    localStorage.setItem('accent-on-dark', onAccent(dark)); localStorage.setItem('accent-on-light', onAccent(light));
    if (saveLocal !== false) localStorage.setItem('accent', custom ? dark : id);
  } catch (e) { }
  S.accent = custom ? dark : id;
  markSwatches();
}
function markSwatches() {
  const cur = currentAccentId();
  $$('#swatches .swatch, #vwSwatches .swatch').forEach(b => b.classList.toggle('on', b.dataset.acc === 'custom' ? String(cur).charAt(0) === '#' : b.dataset.acc === cur));
  const pick = $('#accentPick') || $('#vwAccentPick'); if (pick && String(cur).charAt(0) === '#') pick.value = cur;
}
function buildSwatches(host, withSave) {
  if (!host) return;
  const pickId = host.id === 'vwSwatches' ? 'vwAccentPick' : 'accentPick';
  host.innerHTML = ACCENTS.map(a => `<button type="button" class="swatch" data-acc="${a.id}" title="${a.label}" style="--sw:${a.dark}" aria-label="${a.label} accent"></button>`).join('') +
    `<label class="swatch custom" data-acc="custom" title="Custom colour"><input type="color" id="${pickId}" value="#3ad6ff" aria-label="custom accent"><span>+</span></label>`;
  host.querySelectorAll('.swatch[data-acc]').forEach(b => {
    if (b.dataset.acc === 'custom') return;
    b.onclick = () => { applyAccent(b.dataset.acc); if (typeof rebuildVisuals === 'function') rebuildVisuals(); };
  });
  const pick = host.querySelector('input[type=color]');
  if (pick) pick.oninput = e => { applyAccent(e.target.value); if (typeof rebuildVisuals === 'function') rebuildVisuals(); };
  markSwatches();
}

/* ---------------- firmware card ---------------- */
async function loadFirmware() {
  const box = $('#fwList'); if (!box) return;
  try {
    const m = await jget('/firmware/manifest.json', 4000);
    if ($('#fwTag')) $('#fwTag').textContent = 'v' + (m.version || (S.cfg && S.cfg.fw) || '?');
    box.innerHTML = `<table><thead><tr><th>Image</th><th>Size</th><th></th></tr></thead><tbody>${(m.files || []).map(f => {
      const link = f.onDevice ? `<button type="button" class="pri fw-dl" data-path="${f.path}" data-name="${f.name}" style="display:inline-block;padding:8px 12px;border-radius:9px">⬇ Download</button>` : `<span class="muted">Not stored on the station (LittleFS space)</span>`;
      const sha = f.sha256 ? `<div class="small mono" style="word-break:break-all;margin-top:4px">SHA-256 ${f.sha256}</div>` : '';
      return `<tr><td><b>${f.label || f.name}</b><div class="small muted">${f.note || ''}</div>${sha}</td><td class="mono">${(f.size / 1024).toFixed(0)} KB</td><td>${link}</td></tr>`;
    }).join('')}</tbody></table>`;
    box.querySelectorAll('.fw-dl').forEach(b => b.onclick = async () => {
      try {
        const r = await api(b.dataset.path); const blob = await r.blob();
        const a = document.createElement('a'); a.href = URL.createObjectURL(blob); a.download = b.dataset.name; a.click();
      } catch (e) { toast('Download failed: ' + (e.message || e)); }
    });
  } catch (e) {
    box.innerHTML = `<div class="note">Could not read the firmware list. Use <a href="/update">/update</a> with a copy of <code>firmware-gsm.bin</code> from the project <code>release/</code> folder, or flash with esptool.</div>`;
  }
}

/* ---------------- site map ---------------- */
const MapS = { z: +(localStorage.getItem('mapZ') || 16), layer: localStorage.getItem('mapLayer') || 'sat', online: false, tilesKey: '' };
function merc(lon, lat) { const s = Math.min(.9999, Math.max(-.9999, Math.sin(lat * Math.PI / 180))); return { x: (lon + 180) / 360, y: (1 - Math.log((1 + s) / (1 - s)) / (2 * Math.PI)) / 2 }; }
function mpp(lat, z) { return 156543.03392 * Math.cos(lat * Math.PI / 180) / Math.pow(2, z); }
let _tileDb;
function tileDb() { if (_tileDb) return _tileDb; _tileDb = new Promise((res, rej) => { const r = indexedDB.open('sedge-tiles', 1); r.onupgradeneeded = () => r.result.createObjectStore('t'); r.onsuccess = () => res(r.result); r.onerror = () => rej(r.error); }); return _tileDb; }
async function tileGet(k) { try { const db = await tileDb(); return await new Promise(res => { const q = db.transaction('t').objectStore('t').get(k); q.onsuccess = () => res(q.result || null); q.onerror = () => res(null); }); } catch (e) { return null; } }
async function tilePut(k, blob) { try { const db = await tileDb(); db.transaction('t', 'readwrite').objectStore('t').put(blob, k); } catch (e) { } }
function tileSrc(layer, z, x, y) {
  const n = 1 << z; x = ((x % n) + n) % n; if (y < 0 || y >= n) return null;
  return layer === 'sat' ? `https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/${z}/${y}/${x}` : `https://tile.openstreetmap.org/${z}/${x}/${y}.png`;
}
async function loadTile(layer, z, x, y) {
  const key = `${layer}/${z}/${x}/${y}`, cached = await tileGet(key);
  if (cached) return URL.createObjectURL(cached);
  const url = tileSrc(layer, z, x, y); if (!url) return null;
  try {
    const r = await fetch(url, { mode: 'cors', signal: AbortSignal.timeout(4000) });
    if (!r.ok) throw 0;
    const b = await r.blob();
    if (b.size > 400) { await tilePut(key, b); return URL.createObjectURL(b); }
  } catch (e) { }
  return url;
}
async function renderMapTiles(force) {
  const el = $('#mapTiles'), box = $('#siteMap'), C = S.cfg; if (!el || !box || !C || C.lat == null) return;
  const W = box.clientWidth, H = box.clientHeight; if (!W) return;
  const z = MapS.z, m = merc(+C.lon, +C.lat), world = 256 * (1 << z), cx = m.x * world, cy = m.y * world;
  const key = `${MapS.layer}|${z}|${(+C.lat).toFixed(5)}|${(+C.lon).toFixed(5)}|${W}x${H}`;
  if (!force && key === MapS.tilesKey && el.childElementCount) { renderMapOverlay(); return; }
  MapS.tilesKey = key;
  const x0 = Math.floor((cx - W / 2) / 256), x1 = Math.floor((cx + W / 2) / 256);
  const y0 = Math.floor((cy - H / 2) / 256), y1 = Math.floor((cy + H / 2) / 256);
  const jobs = [];
  for (let y = y0; y <= y1; y++) for (let x = x0; x <= x1; x++) jobs.push({ x, y, left: x * 256 - (cx - W / 2), top: y * 256 - (cy - H / 2) });
  el.innerHTML = jobs.map((j, i) => `<img data-i="${i}" alt="" style="left:${Math.round(j.left)}px;top:${Math.round(j.top)}px">`).join('');
  await Promise.all(jobs.map(async (j, i) => {
    const src = await loadTile(MapS.layer, z, j.x, j.y);
    const img = el.querySelector(`img[data-i="${i}"]`); if (!img || !src) return;
    await new Promise(res => { img.onload = () => res(); img.onerror = () => { img.remove(); res(); }; img.src = src; setTimeout(res, 4500); });
  }));
  const painted = [...el.querySelectorAll('img')].filter(i => i.complete && i.naturalWidth > 16).length;
  MapS.online = painted > 0; box.classList.toggle('map-offline', !MapS.online);
  renderMapOverlay();
}
function renderMapOverlay() {
  const svg = $('#mapSvg'), box = $('#siteMap'), C = S.cfg; if (!svg || !box || !C) return;
  const W = box.clientWidth, H = box.clientHeight; if (!W) return;
  svg.setAttribute('viewBox', `0 0 ${W} ${H}`); svg.setAttribute('width', W); svg.setAttribute('height', H);
  const online = !!(MapS.online && !box.classList.contains('map-offline'));
  const pxm = mpp(+C.lat, MapS.z), offMpp = 500 / (Math.min(W, H) / 2 - 36), scale = online ? pxm : offMpp;
  const cx = W / 2, cy = H / 2, acc = cvar('--cy') || '#3ad6ff', txt = cvar('--txt') || '#e4ebf5', mut = cvar('--mut') || '#8e9db4', line = cvar('--line2') || '#4d5b73', panel = cvar('--panel') || '#252e3f';
  const Lw = S.live && S.live.w, from = Lw && Lw.d > 0 ? Lw.d : (Lw && Lw.d2 > 0 ? Lw.d2 : null), spd = Lw ? (Lw.s2 ?? Lw.s) : null;
  const to = from != null ? (from + 180) % 360 : null;
  let fFrom = null;
  if (S.wx && typeof wxRows === 'function') { const f = wxAt(wxRows(S.wx), Lw && S.live ? S.live.t : Date.now() / 1000); if (f && f.d != null) fFrom = f.d; }
  const r0 = Math.min(W, H) / 2 - 8;
  const rings = [100, 200, 500].filter(m => m / scale < r0 - 18);
  const ringSvg = rings.map((m, i) => { const r = m / scale, ang = (40 - 90) * Math.PI / 180; return `<circle cx="${cx}" cy="${cy}" r="${r}" fill="none" stroke="${line}" stroke-width="1" stroke-dasharray="${i === rings.length - 1 ? '0' : '4 4'}" opacity=".75"/><text x="${cx + Math.cos(ang) * r}" y="${cy + Math.sin(ang) * r - 3}" fill="${mut}" font-size="10" font-family="ui-monospace,monospace">${m} m</text>`; }).join('');
  let ticks = '';
  for (let d = 0; d < 360; d += 10) {
    if (d % 90 === 0) continue;
    const rad = (d - 90) * Math.PI / 180, r1 = r0 - (d % 30 === 0 ? 10 : 5);
    ticks += `<line x1="${cx + Math.cos(rad) * r0}" y1="${cy + Math.sin(rad) * r0}" x2="${cx + Math.cos(rad) * r1}" y2="${cy + Math.sin(rad) * r1}" stroke="${line}" stroke-width="1" opacity="${online ? .35 : .85}"/>`;
  }
  const halo = online ? `stroke="rgba(0,0,0,.55)" stroke-width="3" paint-order="stroke" stroke-linejoin="round"` : '';
  const letters = [['N', 0, '#ff5470'], ['E', 90, online ? '#fff' : txt], ['S', 180, online ? '#fff' : txt], ['W', 270, online ? '#fff' : txt]].map(([lab, d, col]) => {
    const rad = (d - 90) * Math.PI / 180, r = r0 - 6;
    return `<text x="${cx + Math.cos(rad) * r}" y="${cy + Math.sin(rad) * r + 5}" text-anchor="middle" fill="${col}" font-size="15" font-weight="700" font-family="system-ui" ${halo}>${lab}</text>`;
  }).join('');
  const arrow = (dirTo, color, wide, op) => {
    const Lng = Math.min(W, H) * (wide ? .36 : .26), w = wide ? 18 : 10;
    return `<g transform="translate(${cx} ${cy}) rotate(${dirTo})" opacity="${op}"><path d="M0 ${-Lng} L${w * .55} ${-Lng + w * 1.8} L${w * .2} ${-Lng + w * 1.55} L${w * .2} ${Lng * .5} L${-w * .2} ${Lng * .5} L${-w * .2} ${-Lng + w * 1.55} L${-w * .55} ${-Lng + w * 1.8} Z" fill="${color}" stroke="${panel}" stroke-width="1.2"/></g>`;
  };
  const windArr = to != null ? arrow(to, acc, true, 1) : '';
  const fcArr = fFrom != null ? arrow((fFrom + 180) % 360, cvar('--am') || '#ffc046', false, .55) : '';
  const label = from != null ? `wind from ${Math.round(from)}° ${card(from)}${spd != null ? `, ${sp(spd)} ${U[unit()].l}` : ''}` : 'waiting for a vane reading';
  const sub = `${C.siteName || 'Site'} · ${(+C.lat).toFixed(5)}, ${(+C.lon).toFixed(5)} · ${C.elevation || 0} m`;
  const fcLbl = fFrom != null ? `forecast from ${Math.round(fFrom)}° ${card(fFrom)}` : '';
  const mark = `<circle cx="${cx}" cy="${cy}" r="5.5" fill="${acc}" stroke="${txt}" stroke-width="2"/>`;
  const grid = online ? '' : `<rect width="${W}" height="${H}" fill="${cvar('--bg2') || '#232c3e'}"/><g stroke="${line}" stroke-width="1" opacity=".4">${Array.from({ length: 9 }, (_, i) => { const x = W * (i + 1) / 10, y = H * (i + 1) / 10; return `<line x1="${x}" y1="0" x2="${x}" y2="${H}"/><line x1="0" y1="${y}" x2="${W}" y2="${y}"/>`; }).join('')}</g>`;
  let extra = '';
  if (online) {
    const nice = [50, 100, 200, 250, 500, 1000].find(m => m / pxm < W * .28) || 500, bw = nice / pxm;
    extra = `<g><rect x="12" y="${H - 28}" width="${bw}" height="5" fill="${txt}"/><text x="${12 + bw / 2}" y="${H - 32}" text-anchor="middle" fill="${txt}" font-size="11" font-family="ui-monospace,monospace">${nice >= 1000 ? nice / 1000 + ' km' : nice + ' m'}</text></g>`;
  }
  svg.innerHTML = `${grid}${online ? '' : ringSvg}${ticks}${letters}${fcArr}${windArr}${mark}${extra}`;
  const staHasNet = !!(S.live && S.live.net && (S.live.net.sta || S.live.net.data));
  const attr = online
    ? (MapS.layer === 'sat' ? 'Tiles © Esri — Source: Esri, Maxar, Earthstar Geographics, and the GIS User Community.' : 'Map tiles © OpenStreetMap contributors.')
    : (staHasNet
      ? 'The station is online, but this phone cannot load map tiles over the hotspot (tiles are not proxied — too heavy for the ESP). The offline plot still shows wind direction. The forecast is served from the station when it has a cached copy.'
      : 'No map tiles (this phone has no internet, or they were blocked). Offline plot: N up, rings in metres.');
  const st = $('#mapStat'); if (st) st.innerHTML = `<b>${label}</b><br>${sub}${fcLbl ? `<br>${fcLbl}` : ''}`;
  const at = $('#mapAttr'); if (at) at.textContent = attr + ' The big arrow is the direction the wind blows TO.';
}
function initMap() {
  $$('#mapLayer button').forEach(b => { b.classList.toggle('on', b.dataset.l === MapS.layer); b.onclick = () => { MapS.layer = b.dataset.l; localStorage.setItem('mapLayer', MapS.layer); $$('#mapLayer button').forEach(x => x.classList.toggle('on', x === b)); renderMapTiles(true); }; });
  const cz = z => Math.max(12, Math.min(18, z));
  if ($('#mapIn')) $('#mapIn').onclick = () => { MapS.z = cz(MapS.z + 1); localStorage.setItem('mapZ', MapS.z); renderMapTiles(true); };
  if ($('#mapOut')) $('#mapOut').onclick = () => { MapS.z = cz(MapS.z - 1); localStorage.setItem('mapZ', MapS.z); renderMapTiles(true); };
  window.addEventListener('resize', () => { if (S.page === 'live') { MapS.tilesKey = ''; renderMapTiles(); } });
}

if (document.getElementById('pg-live')) init();  // the offline viewer re-uses this file's chart code
