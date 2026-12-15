/* Offline viewer: re-uses TChart / drawRose / helpers from the dashboard's app.js (inlined above). */
'use strict';
S.cfg = { tzOffsetMin: 120, units: 'kmh', dirMin: 113, dirMax: 247, flyMin: 12, flyMax: 30, flyGustMax: 35 };
const V = { sets: [], rows: [], view: null, ev: 'gust' };
const DAY = 86400;
const UNITF = { kmh: 3.6, kts: 1.943844, ms: 1, m_s: 1, mph: 2.236936 };

/* ---------- parsing ---------- */
function parseCSV(text, name) {
  const lines = text.trim().split(/\r?\n/); const hdr = lines.shift().split(',').map(s => s.trim());
  const idx = k => hdr.findIndex(h => h.startsWith(k)); const iE = idx('epoch'), iS = idx('wind_avg'), iG = idx('gust'), iL = idx('lull'), iD = idx('dir_deg'), iSd = idx('dir_sd'), iR = idx('rain');
  if (iE < 0 || iS < 0) throw new Error('not a Sedgefield Wind CSV (needs epoch_utc and wind_avg_* columns)');
  const u = hdr[iS].replace('wind_avg_', ''), f = UNITF[u] || 3.6; const rows = [];
  for (const ln of lines) { const c = ln.split(','); const t = +c[iE]; if (!t) continue;
    rows.push({ t, s: +c[iS] / f, g: iG >= 0 ? +c[iG] / f : null, l: iL >= 0 ? +c[iL] / f : null, d: c[iD] === '' || c[iD] == null ? -1 : +c[iD], sd: iSd >= 0 ? +c[iSd] : 0, r: iR >= 0 ? +c[iR] || 0 : 0 }); }
  return { name, rows, step: inferStep(rows) };
}
function parseJSON(text, name) {
  const j = JSON.parse(text); if (!j.rows) throw new Error('no "rows" in JSON');
  const cols = j.cols || ['t', 's', 'g', 'l', 'd', 'r', 'sd']; const ix = k => cols.indexOf(k);
  const rows = j.rows.map(a => ({ t: a[ix('t')], s: a[ix('s')], g: a[ix('g')], l: a[ix('l')], d: a[ix('d')], r: a[ix('r')] || 0, sd: ix('sd') >= 0 ? a[ix('sd')] : 0 }));
  return { name, rows, step: j.step || inferStep(rows) };
}
function inferStep(rows) { if (rows.length < 3) return 60; const d = []; for (let i = 1; i < Math.min(rows.length, 200); i++) d.push(rows[i].t - rows[i - 1].t); d.sort((a, b) => a - b); return Math.max(60, d[d.length >> 1]); }

/* ---------- merge + de-duplicate ---------- */
function merge() {
  // Finest data wins: rows of a coarser (or later, same-resolution) file are skipped wherever an
  // already-merged file covers any minute of their interval -> no duplicate rows, no double-counted rain.
  const sets = [...V.sets].sort((a, b) => a.step - b.step), covered = new Set(), out = [];
  for (const set of sets) {
    const mine = [];
    for (const r of set.rows) {
      const m0 = Math.floor(r.t / 60), m1 = Math.floor((r.t + set.step - 1) / 60); let hit = false;
      for (let m = m0; m <= m1 && !hit; m++) hit = covered.has(m);
      if (hit) continue; out.push(Object.assign({ step: set.step }, r)); mine.push([m0, m1]);
    }
    for (const [m0, m1] of mine) for (let m = m0; m <= m1; m++) covered.add(m);
  }
  V.rows = out.sort((a, b) => a.t - b.t);
}
async function addFiles(list) {
  let ok = 0;
  for (const f of list) {
    try { const txt = await f.text(); const set = f.name.toLowerCase().endsWith('.json') || txt.trim()[0] === '{' ? parseJSON(txt, f.name) : parseCSV(txt, f.name);
      if (!set.rows.length) throw new Error('no rows'); V.sets = V.sets.filter(s => s.name !== f.name).concat(set); ok++; }
    catch (e) { toast(`${f.name}: ${e.message}`); }
  }
  if (ok) refreshAll(true);
}
function refreshAll(resetView) {
  merge(); const n = V.rows.length;
  $('#chips').innerHTML = V.sets.map((s, i) => `<span class="chip">${s.name} · ${s.rows.length} rows · ${s.step >= 3600 ? s.step / 3600 + ' h' : s.step / 60 + ' min'}<button data-i="${i}" title="remove">✕</button></span>`).join('');
  $$('#chips button').forEach(b => b.onclick = () => { V.sets.splice(+b.dataset.i, 1); refreshAll(true); });
  $('#loadInfo').textContent = n ? `${n} merged rows · ${fmtFull(V.rows[0].t)} → ${fmtFull(V.rows[n - 1].t)}` : '';
  $('#app').classList.toggle('hide', !n); if (!n) return;
  if (resetView || !V.view) V.view = [V.rows[0].t, V.rows[n - 1].t + V.rows[n - 1].step];
  setView(V.view[0], V.view[1]);
}

/* ---------- view ---------- */
function aggregate(rows, t0, t1, maxPts) {
  const step = Math.max(60, Math.ceil((t1 - t0) / maxPts / 60) * 60), out = []; let b = null;
  const flush = () => { if (!b) return; const n = b.n || 1; out.push({ t: b.t, s: b.s / n, g: b.g, l: b.l === 1e9 ? 0 : b.l, d: b.nd ? Math.round((Math.atan2(b.x, b.y) * 180 / Math.PI + 360) % 360) : -1, r: b.r, sd: b.nd ? b.sd / b.nd : 0 }); b = null; };
  for (const r of rows) { if (r.t < t0 || r.t > t1) continue; const bt = Math.floor(r.t / step) * step;
    if (!b || b.t !== bt) { flush(); b = { t: bt, s: 0, n: 0, g: 0, l: 1e9, x: 0, y: 0, nd: 0, r: 0, sd: 0 }; }
    if (r.s != null) { b.s += r.s; b.n++; b.g = Math.max(b.g, r.g ?? r.s); b.l = Math.min(b.l, r.l ?? r.s); }
    if (r.d >= 0) { b.x += Math.sin(r.d * Math.PI / 180); b.y += Math.cos(r.d * Math.PI / 180); b.nd++; b.sd += r.sd || 0; } b.r += r.r || 0; }
  flush(); return { rows: out, step };
}
function inRange() { return V.rows.filter(r => r.t >= V.view[0] && r.t <= V.view[1]); }
function setView(a, b) {
  const n = V.rows.length; if (!n) return; const lo = V.rows[0].t - DAY, hi = V.rows[n - 1].t + DAY;
  if (b - a < 600) { const m = (a + b) / 2; a = m - 300; b = m + 300; } a = Math.max(lo, a); b = Math.min(hi, b); V.view = [a, b];
  $('#vFrom').value = toLocalInput(a); $('#vTo').value = toLocalInput(b);
  const sel = inRange(), ag = aggregate(sel, a, b, Math.min(1400, Math.max(300, innerWidth)));
  let cum = 0; ag.rows.forEach(r => { cum += r.r; r.cum = cum; });
  [cSpd, cDir].forEach(c => c.o.gap = ag.step * 3);
  cSpd.set(ag.rows, a, b); cDir.set(ag.rows, a, b); cRain.set(ag.rows, a, b); drawRose($('#cRose'), sel.length > 6000 ? ag.rows : sel);
  stats(sel); events(sel);
}
function stats(sel) {
  const v = sel.filter(r => r.s != null), n = v.length || 1; const avg = v.reduce((a, r) => a + r.s, 0) / n;
  const mg = v.reduce((m, r) => (r.g ?? 0) > m.g ? { g: r.g, t: r.t } : m, { g: 0, t: 0 }); let x = 0, y = 0; v.forEach(r => { if (r.d >= 0) { x += Math.sin(r.d * Math.PI / 180); y += Math.cos(r.d * Math.PI / 180); } });
  const pd = (Math.atan2(x, y) * 180 / Math.PI + 360) % 360, rain = sel.reduce((a, r) => a + (r.r || 0), 0); const fl = sel.filter(flyOk);
  const flyMin = fl.reduce((a, r) => a + r.step / 60, 0), span = (V.view[1] - V.view[0]) / 3600;
  const k = (l, val, u = '') => `<div><small>${l}</small><b>${val}</b><em>${u}</em></div>`;
  $('#stats').innerHTML = k('Range', span > 48 ? (span / 24).toFixed(1) : span.toFixed(1), span > 48 ? 'days' : 'h') + k('Mean wind', sp(avg), U[unit()].l) + k('Max gust', sp(mg.g), `${U[unit()].l} · ${mg.t ? fmtFull(mg.t) : ''}`) +
    k('Prevailing', v.length ? `${card(pd)} ${pd.toFixed(0)}°` : '–') + k('Rain total', rain.toFixed(1), 'mm') + k('Flyable', (flyMin / 60).toFixed(1), `h (${(fl.length / n * 100).toFixed(0)}%)`) + k('Rows', sel.length);
}
const L = () => ({ min: +$('#lMin').value, max: +$('#lMax').value, gust: +$('#lGust').value, d0: +$('#lD0').value, d1: +$('#lD1').value, dir: $('#lDirOn').checked, gOn: $('#lGustOn').checked, dur: +$('#lDur').value });
function flyOk(r) { const l = L(), k = r.s * 3.6; if (k < l.min || k > l.max) return false; if (l.gOn && (r.g ?? r.s) * 3.6 > l.gust) return false;
  if (l.dir) { if (r.d < 0) return false; if (l.d0 <= l.d1 ? (r.d < l.d0 || r.d > l.d1) : (r.d < l.d0 && r.d > l.d1)) return false; } return true; }

/* ---------- event finder ---------- */
function events(sel) {
  let items = [];
  if (V.ev === 'gust') { // top 12 gusts, at least 1 h apart
    const s = [...sel].filter(r => r.g != null).sort((a, b) => b.g - a.g);
    for (const r of s) { if (items.length >= 12) break; if (items.some(i => Math.abs(i.t - r.t) < 3600)) continue; items.push({ t: r.t, a: r.t - 3 * 3600, b: r.t + 3 * 3600, title: `${sp(r.g)} ${U[unit()].l} gust`, sub: `${fmtFull(r.t)} · avg ${sp(r.s)} from ${card(r.d)}` }); }
  } else if (V.ev === 'rain') { // wet spells separated by >= 2 h dry
    let cur = null; for (const r of sel) { if (r.r > 0) { if (cur && r.t - cur.last <= 7200) { cur.last = r.t; cur.mm += r.r; cur.peak = Math.max(cur.peak, r.r * 3600 / r.step); } else { if (cur) items.push(cur); cur = { t: r.t, last: r.t, mm: r.r, peak: r.r * 3600 / r.step }; } } }
    if (cur) items.push(cur); items = items.sort((a, b) => b.mm - a.mm).slice(0, 20).map(e => ({ t: e.t, a: e.t - 3600, b: e.last + 3600, title: `${e.mm.toFixed(1)} mm`, sub: `${fmtFull(e.t)} → ${fmtHM(e.last)} · peak ${e.peak.toFixed(1)} mm/h` }));
  } else { // flyable windows >= min duration
    let cur = null; const out = []; for (const r of sel) { if (flyOk(r)) { if (cur && r.t - cur.last <= r.step * 2) { cur.last = r.t; cur.s += r.s; cur.n++; } else { if (cur) out.push(cur); cur = { t: r.t, last: r.t, s: r.s, n: 1, step: r.step }; } } }
    if (cur) out.push(cur); items = out.filter(e => (e.last - e.t + e.step) / 60 >= L().dur).sort((a, b) => (b.last - b.t) - (a.last - a.t)).slice(0, 25)
      .map(e => ({ t: e.t, a: e.t - 1800, b: e.last + 1800, title: `${((e.last - e.t + e.step) / 3600).toFixed(1)} h flyable`, sub: `${fmtFull(e.t)} → ${fmtHM(e.last + e.step)} · avg ${sp(e.s / e.n)} ${U[unit()].l}` }));
  }
  $('#evList').innerHTML = items.length ? items.map((e, i) => `<div class="ev" data-i="${i}"><div><b>${e.title}</b><div class="small muted">${e.sub}</div></div><span class="muted">›</span></div>`).join('') : '<p class="small muted">No events in this range.</p>';
  $$('#evList .ev').forEach(d => d.onclick = () => { const e = items[+d.dataset.i]; setView(e.a, e.b); });
}

/* ---------- export ---------- */
function exportCsv() {
  const u = unit(), f = U[u].f, sel = inRange(); const lines = [`time_local,epoch_utc,wind_avg_${u === 'ms' ? 'm_s' : u},gust_${u === 'ms' ? 'm_s' : u},lull_${u === 'ms' ? 'm_s' : u},dir_deg_true,dir_sd_deg,rain_mm`];
  for (const r of sel) { const d = lt(r.t); lines.push(`${d.getUTCFullYear()}-${pad(d.getUTCMonth() + 1)}-${pad(d.getUTCDate())} ${pad(d.getUTCHours())}:${pad(d.getUTCMinutes())},${r.t},${(r.s * f).toFixed(1)},${((r.g ?? r.s) * f).toFixed(1)},${((r.l ?? r.s) * f).toFixed(1)},${r.d >= 0 ? r.d : ''},${(r.sd || 0).toFixed(0)},${(r.r || 0).toFixed(2)}`); }
  const a = document.createElement('a'); a.href = URL.createObjectURL(new Blob([lines.join('\n') + '\n'], { type: 'text/csv' }));
  a.download = `wind-${toLocalInput(V.view[0]).slice(0, 10)}_${toLocalInput(V.view[1]).slice(0, 10)}.csv`; a.click(); toast(`Exported ${sel.length} rows`);
}

/* ---------- demo data (same shape as a device export) ---------- */
function demo() {
  const now = Math.floor(Date.now() / 60000) * 60, rows = []; let seed = 3; const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
  for (let t = now - 10 * DAY; t <= now; t += 300) { const lh = ((t + 7200) % DAY) / 3600, day = Math.floor((t + 7200) / DAY), sea = Math.max(0, Math.sin((lh - 9.5) / 9 * Math.PI)), syn = .5 + .5 * Math.sin(day * 1.3);
    const s = Math.max(0, 1.5 + 5.5 * sea * (.6 + .6 * syn) + 1.2 * syn + (rnd() - .5) * 2); const d = Math.round((320 - 108 * sea + 25 * Math.sin(t / 1800 + day) + (rnd() - .5) * 20 + 360) % 360);
    const rain = day % 4 === 1 && lh > 2 && lh < 8 ? +(0.2794 * Math.round(rnd() * 3)).toFixed(2) : 0; rows.push({ t, s, g: s * (1.2 + rnd() * .35), l: s * (.55 + rnd() * .2), d, r: rain, sd: 8 + rnd() * 10 }); }
  V.sets = [{ name: 'demo-10-days.json', rows, step: 300 }]; refreshAll(true);
}

/* ---------- boot ---------- */
let cSpd, cDir, cRain;
function vinit() {
  applyThemeV(localStorage.getItem('theme') || 'dark');
  if (typeof buildSwatches === 'function') { buildSwatches($('#vwSwatches'), false); applyAccent(currentAccentId(), false); }
  const tip = r => [`avg ${sp(r.s)} ${U[unit()].l}`, `gust ${sp(r.g)} ${U[unit()].l}`, `lull ${sp(r.l)} ${U[unit()].l}`, `dir ${card(r.d)} ${r.d >= 0 ? r.d + '°' : ''}`, `rain ${(r.r || 0).toFixed(2)} mm`];
  const zoom = (a, b) => setView(a, b);
  cSpd = new TChart($('#cSpd'), { series: [{ type: 'band', color: 'rgba(58,214,255,.16)', v: r => cv(r.l), v2: r => cv(r.g) }, { type: 'line', color: '#b48cff', w: 1, v: r => cv(r.g) }, { type: 'line', color: '#3ad6ff', w: 2, v: r => cv(r.s) }], tip, onZoom: zoom, onView: zoom });
  cDir = new TChart($('#cDir'), { yMax: 360, yTicks: [0, 90, 180, 270, 360], yFmt: v => ({ 0: 'N', 90: 'E', 180: 'S', 270: 'W', 360: 'N' })[v], series: [{ type: 'dots', v: r => r.d, colorFn: r => speedColor(r.s) }], tip, onZoom: zoom, onView: zoom,
    bands: () => { const l = L(); if (!l.dir) return []; const c = 'rgba(54,227,154,.08)'; return l.d0 <= l.d1 ? [{ from: l.d0, to: l.d1, c }] : [{ from: l.d0, to: 360, c }, { from: 0, to: l.d1, c }]; } });
  cRain = new TChart($('#cRain'), { series: [{ type: 'bar', color: '#4da3ff', v: r => r.r }], right: { color: '#36e39a', v: r => r.cum }, tip: r => [`rain ${r.r.toFixed(2)} mm`, `cumulative ${r.cum.toFixed(1)} mm`], onZoom: zoom, onView: zoom });
  const drop = $('#drop'), inp = $('#files');
  drop.onclick = () => inp.click(); inp.onchange = () => { addFiles([...inp.files]); inp.value = ''; };
  ['dragenter', 'dragover'].forEach(ev => document.addEventListener(ev, e => { e.preventDefault(); drop.classList.add('over'); }));
  ['dragleave', 'drop'].forEach(ev => document.addEventListener(ev, e => { e.preventDefault(); if (ev === 'drop' || e.target === drop) drop.classList.remove('over'); }));
  document.addEventListener('drop', e => { if (e.dataTransfer.files.length) addFiles([...e.dataTransfer.files]); });
  $('#demoBtn').onclick = demo;
  $$('#unitSeg button').forEach(b => b.onclick = () => { S.units = b.dataset.u; localStorage.setItem('units', S.units); markU(); if (V.rows.length) setView(...V.view); });
  $$('#presets button').forEach(b => b.onclick = () => { const n = V.rows.length; if (!n) return; const end = V.rows[n - 1].t + V.rows[n - 1].step; setView(b.dataset.p === 'all' ? V.rows[0].t : end - b.dataset.p * DAY, end); });
  $('#vFrom').onchange = $('#vTo').onchange = () => setView(fromLocalInput($('#vFrom').value), fromLocalInput($('#vTo').value));
  const span = () => V.view[1] - V.view[0];
  $('#panL').onclick = () => setView(V.view[0] - span() / 2, V.view[1] - span() / 2); $('#panR').onclick = () => setView(V.view[0] + span() / 2, V.view[1] + span() / 2);
  $('#zIn').onclick = () => setView(V.view[0] + span() / 4, V.view[1] - span() / 4); $('#zOut').onclick = () => setView(V.view[0] - span() / 2, V.view[1] + span() / 2);
  document.addEventListener('keydown', e => { if (!V.rows.length || e.target.tagName === 'INPUT') return; if (e.key === 'ArrowLeft') $('#panL').click(); if (e.key === 'ArrowRight') $('#panR').click(); if (e.key === '+') $('#zIn').click(); if (e.key === '-') $('#zOut').click(); });
  $('#expCsv').onclick = exportCsv;
  $$('#evSeg button').forEach(b => b.onclick = () => { V.ev = b.dataset.e; $$('#evSeg button').forEach(x => x.classList.toggle('on', x === b)); events(inRange()); });
  $$('#lMin,#lMax,#lGust,#lDur,#lD0,#lD1,#lDirOn,#lGustOn').forEach(i => i.onchange = () => V.rows.length && setView(...V.view));
  $('#themeBtn').onclick = () => { applyThemeV(document.documentElement.dataset.theme === 'dark' ? 'light' : 'dark', true); setTimeout(() => V.rows.length && setView(...V.view), 30); };
  $('#tzl').textContent = tzLbl(); markU();
}
function markU() { $$('#unitSeg button').forEach(b => b.classList.toggle('on', b.dataset.u === unit())); }
function applyThemeV(t, anim) { const r = document.documentElement; if (anim) { r.classList.add('theming'); setTimeout(() => r.classList.remove('theming'), 600); } r.dataset.theme = t; r.style.colorScheme = t; localStorage.setItem('theme', t); $('#themeBtn').classList.toggle('night', t === 'dark'); if (typeof applyAccent === 'function') applyAccent(currentAccentId(), false); }
vinit();
