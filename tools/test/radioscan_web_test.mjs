// Pure helpers of websrc/js/radioscan.js (chart scale, Wi-Fi overlap, recommendation). Usage: node tools/test/radioscan_web_test.mjs
import { createRequire } from "node:module";
import assert from "node:assert/strict";
const r = createRequire(import.meta.url)("../../websrc/js/radioscan.js");
assert.equal(r.rscPct(-100), 0); assert.equal(r.rscPct(-20), 100); assert.equal(r.rscPct(-60), 50); assert.equal(r.rscPct(-130), 0);
assert.equal(r.rscColor(0), "hsl(120, 70%, 45%)"); assert.equal(r.rscColor(100), "hsl(0, 70%, 45%)");
assert.equal(r.rscZbMhz(11), 2405); assert.equal(r.rscZbMhz(26), 2480); assert.equal(r.rscWifiMhz(1), 2412); assert.equal(r.rscWifiMhz(13), 2472);
// Wi-Fi 1 covers Zigbee 11-14, Wi-Fi 6 16-19, Wi-Fi 11 21-24; 15/20/25 are free of 1/6/11
const over = (w) => [...Array(16)].map((_, i) => 11 + i).filter((z) => r.rscOverlap(z, w));
assert.deepEqual(over(1), [11, 12, 13, 14]); assert.deepEqual(over(6), [16, 17, 18, 19]); assert.deepEqual(over(11), [21, 22, 23, 24]);
for (const z of [15, 20, 25, 26]) assert.ok(![1, 6, 11].some((w) => r.rscOverlap(z, w)), "free " + z);
assert.ok(r.rscX(2405) > 0 && r.rscX(2480) < 100 && r.rscX(3000) === 100);
// no data -> null; equal energy -> a 15/20/25 channel; quiet off-list channel loses against the 6 dB penalty
const flat = (v) => [...Array(16)].map((_, i) => ({ ch: 11 + i, dbm: v, peak: v }));
assert.equal(r.rscBest(flat(null)), null);
assert.ok([15, 20, 25].includes(r.rscBest(flat(-90)).ch));
const c = flat(-80); c[12 - 11] = { ch: 12, dbm: -95, peak: -95 }; c[15 - 11] = { ch: 15, dbm: -90, peak: -90 };
assert.equal(r.rscBest(c).ch, 15); // -95+6+3 = -86 vs -90
c[15 - 11].peak = -70; assert.equal(r.rscBest(c).ch, 12); // peak counts, not the last value
// own Wi-Fi channel 6 known: 20 beats 16 although 16 is 4 dB quieter (6 dB list + 10 dB Wi-Fi)
const w = flat(-60); w[16 - 11] = { ch: 16, dbm: -94, peak: -94 }; w[20 - 11] = { ch: 20, dbm: -90, peak: -90 };
assert.equal(r.rscBest(w, 6).ch, 20);
assert.equal(r.rscDurS(3), 2); assert.equal(r.rscDurS(0), 1);
console.log("radioscan_web_test: ok");
