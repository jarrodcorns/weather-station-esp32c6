// node test/host/test_web_caps.js : dashboard-side plausibility caps and robust y range (functions copied out of web/app.js)
const fs = require('fs'), assert = require('assert');
const src = fs.readFileSync(__dirname + '/../../web/app.js', 'utf8');
function grab(re) { const m = src.match(re); assert(m, 'missing ' + re); return m[0]; }
const code = [grab(/const CAP_AVG[^\n]*\n/), grab(/function capSpd[^\n]*\n/), grab(/function capGust[^\n]*\n/),
  grab(/function robustMax[\s\S]*?\n\}\n/), grab(/function histRows[\s\S]*?\n\}\n/)].join('\n');
const f = new Function(code + '; return { capSpd, capGust, robustMax, histRows };')();
assert.strictEqual(f.capSpd(20), 20); assert.strictEqual(f.capSpd(34), null); assert.strictEqual(f.capSpd(NaN), null); assert.strictEqual(f.capSpd(-1), null);
assert.strictEqual(f.capGust(40, 5), null);      // 144 km/h in 18 km/h air
assert.strictEqual(f.capGust(42, 20), null);     // over 150 km/h
assert.strictEqual(f.capGust(12, 5), 12);
const rows = f.histRows({ rows: [[0, 3, 5, 2, 90, 0, 8], [60, 3, 40, 2, 90, 0, 8], [120, 50, 51, 0, 90, 0, 8], [180, 4, 6, 9, 90, 0, 8], [240, null, null, null, -1, 0, 0]] });
assert.strictEqual(rows.length, 4);                       // the 50 m/s average row is dropped
assert.strictEqual(rows[1].g, 3);                         // the 144 km/h gust is clamped to the average
assert.strictEqual(rows[2].l, 4);                         // lull above the average clamped
// y range ignores a lone spike / the top 1 %
assert.ok(f.robustMax([5, 6, 7, 8, 40]) < 10);
assert.ok(f.robustMax([5, 6, 7, 8, 9]) === 9);
const many = Array.from({ length: 300 }, (_, i) => 5 + (i % 7)); many[10] = 200; many[11] = 150;
assert.ok(f.robustMax(many) <= 20, 'p99 of 300 values');
const hundred = Array.from({ length: 99 }, () => 30); hundred.push(145);   // FVM-sized set: one 145 km/h gust must not become the y max
assert.ok(f.robustMax(hundred) <= 35, 'p99 of 100 values excludes a lone 145');
assert.strictEqual(f.robustMax([], 1), 1);
console.log('web caps tests passed');
