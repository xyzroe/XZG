// Round trip of the automation editor (websrc/js/automation.js) without a browser:
// every block of xzg_automation_component/schema/example.json is rendered (all controls of the editor) and the rule
// must stay deep-equal (render never writes); then edits through auSet touch only the keys they own.
// usage: node tools/test/automation_roundtrip.mjs [example.json]
import fs from "node:fs"; import vm from "node:vm"; import path from "node:path"; import assert from "node:assert/strict";
import { auExample } from "./au_example.mjs";
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), "../..");
const exf = process.argv[2] || auExample();
if (!exf) { if (process.env.XZG_TEST_ALLOW_SKIP === "1") { console.log("SKIP: example.json not found"); process.exit(0); } console.error("FAIL: example.json not found"); process.exit(1); }
const ex = JSON.parse(fs.readFileSync(exf, "utf8"));
const ctx = { console, i18next: { t: (k, o) => (o && o.defaultValue) || k, language: "en" }, document: { activeElement: {}, getElementById: () => null }, $: () => ({}), setTimeout, Promise, module: { exports: {} } };
ctx.window = ctx; vm.createContext(ctx);
for (const f of ["ui.js", "automation.js"]) vm.runInContext(fs.readFileSync(path.join(root, "websrc/js", f), "utf8").replace(/^const /gm, "var ").replace(/^let /gm, "var "), ctx, { filename: f });
vm.runInContext("auDraw = () => {}", ctx); // the page redraw needs a real DOM; this test covers block rendering and edits only
const A = ctx.module.exports;
// catalog stub with the frozen contract of PLAN.md §3
vm.runInContext(`var AUC = { zb: [{ id: "0x00124b0000000001", name: "Hall motion", online: true }, { id: "0x00124b0000000002", name: "Hall lamp", online: true }], grp: [{ id: "group_5", name: "Living", group: true }],
  ble: [{ id: "A4:C1:38:00:00:01", name: "Fridge" }], irDev: [{ id: 31, name: "TV", kind: "remote", keys: [{ k: "power", label: "Power", preset: "tv_power" }], ok: true }, { id: 32, name: "Bedroom", kind: "ac", keys: [], ok: true, caps: { modes: ["off", "cool", "heat"], fans: ["auto", "high"], swings: [], tmin: 17, tmax: 30, step: 0.5 } }, { id: 34, name: "Pedestal", kind: "fan", keys: [{ k: "power", label: "Power" }, { k: "s1" }, { k: "s2" }, { k: "s3" }, { k: "osc" }], ok: true, caps: { speeds: 3, osc: true, power: true } }], irPre: [{ id: 1, name: "tv_power" }, { id: 2, name: "soundbar_on" }],
  irProto: ["NEC"], bleProps: ["", "temperature", "humidity"], rules: [], vars: ["away"] };
  var aucProps = async (id, m) => /^a4/i.test(id) ? [{ key: "temperature", label: "Temperature", kind: "num", unit: "°C", prop: 1, inst: 1 }, { key: "humidity", kind: "num", prop: 2, inst: 1 }]
    : m === "read" ? [{ key: "occupancy", kind: "bool", opts: [true, false] }, { key: "illuminance", kind: "num", unit: "lx" }, { key: "action", kind: "event", opts: ["single", "double"] }] : [{ key: "state", kind: "enum", opts: ["ON", "OFF", "TOGGLE"] }, { key: "brightness", kind: "num", min: 0, max: 254 }];
  var aucName = (id) => null, aucWord = () => null;`, ctx);
const eq = (a, b, m) => assert.deepEqual(JSON.parse(JSON.stringify(a)), b, m || "mismatch");
const tick = () => new Promise((r) => setTimeout(r, 5));
let n = 0;
for (const pass of [1, 2]) { // pass 1 starts the lazy property loads, pass 2 renders with the properties
  for (const rule of ex.rules) {
    const orig = JSON.parse(JSON.stringify(rule));
    A.AU.r = JSON.parse(JSON.stringify(rule)); A.AU.file = ex;
    for (const s of Object.keys(A.AU_SEC)) (A.AU.r[s] || []).forEach((b, i) => { const h = A.auBlk(s + "." + i, b, s); assert.ok(h.includes("au-blk"), "render " + s); n++; });
    eq(A.AU.r, orig, "render changed rule " + rule.id);
  }
  await tick();
}
// edits own only their keys
A.AU.r = JSON.parse(JSON.stringify(ex.rules[0])); const r = A.AU.r;
A.auSet("when.0", "op", "ne"); assert.equal(r.when[0].ne, true); assert.ok(!("eq" in r.when[0])); assert.equal(r.when[0].key, "occupancy");
A.auSet("if.1", "op", "cross"); A.auSet("if.1", "dir", "up"); assert.equal(r.if[1].cross, 30); assert.equal(r.if[1].dir, "up");
A.auSet("if.1", "op", "gt"); assert.ok(!("dir" in r.if[1])); assert.equal(r.if[1].gt, 30);
A.auSet("do.0", "sk", [null, "brightness"]); A.auSet("do.0", "sv", ["brightness", 128]); eq(r.do[0].set, { state: "ON", brightness: 128 });
A.auSet("do.0", "sk", ["state", null]); eq(r.do[0].set, { brightness: 128 });
A.auSet("if.0", "from", "t"); assert.ok(!("from_off" in r.if[0])); assert.match(r.if[0].from, /^\d/);
r.when.push({ t: "time", at: "07:00" }); A.auSet("when.1", "days", 6); assert.equal(r.when[1].days, 63);
r.do.push({ a: "var", name: "n", set: "1" }); A.auSet("do.3", "vm", "add"); eq(r.do[3], { a: "var", name: "n", add: 1 });
r.do.push({ a: "ble", mac: "A4:C1:38:00:00:01", x: 1 }); A.auSet("do.4", "bon", true); eq(r.do[4], { a: "ble", mac: "A4:C1:38:00:00:01", x: 1, json: { mac: "A4:C1:38:00:00:01", enabled: true }, cmd: "set" });
A.AU.r = JSON.parse(JSON.stringify(ex.rules[2])); A.auSet("when.0", "bp", "2:1"); assert.equal(A.AU.r.when[0].prop, 2); assert.equal(A.AU.r.when[0].for, 300);
// IR virtual device (SCHEMA.md "ir" action with dev): remote key -> press, air conditioner -> set, fields from the caps
{ const r2 = A.AU.r = { id: 9, when: [{ t: "boot" }], do: [{ a: "ir", preset: "tv_power" }] };
  A.auSet("do.0", "irm", "dev"); eq(r2.do[0], { a: "ir" });
  A.auSet("do.0", "irDev", "31"); A.auSet("do.0", "irk", "power"); eq(r2.do[0], { a: "ir", dev: 31, k: "power" });
  assert.ok(A.auBlk("do.0", r2.do[0], "do").includes('data-k="irk"'), "remote: key picker");
  A.auSet("do.0", "irDev", "32"); eq(r2.do[0], { a: "ir", dev: 32, set: { on: true } });
  A.auSet("do.0", "iam", "cool"); A.auSet("do.0", "iat", "23.5"); A.auSet("do.0", "iaf", "high"); eq(r2.do[0], { a: "ir", dev: 32, set: { mode: "cool", temp: 23.5, fan: "high" } });
  A.auSet("do.0", "iaf", ""); A.auSet("do.0", "iap", false); eq(r2.do[0].set, { temp: 23.5, on: false });
  A.auSet("do.0", "iap", "toggle"); eq(r2.do[0].set, { temp: 23.5, on: "toggle" }); // the string is kept, not turned into a bool
  assert.ok(A.auBlk("do.0", r2.do[0], "do").includes('data-k="iap" data-v="&quot;toggle&quot;"'), "ac: power segment offers toggle");
  A.auSet("do.0", "iap", false);
  const h = A.auBlk("do.0", r2.do[0], "do"); assert.ok(h.includes('data-k="iam"') && h.includes('data-k="iat"') && h.includes('data-k="iaf"') && !h.includes('data-k="ias"') && h.includes(">30°<"), "ac: controls from caps");
  eq(r2.do[0], { a: "ir", dev: 32, set: { temp: 23.5, on: false } }, "render keeps the ir block");
  assert.match(A.auSum("do", r2.do[0]), /Bedroom.*23\.5°/, "summary of an ac action");
  A.auSet("do.0", "irm", "preset"); eq(r2.do[0], { a: "ir" });
  // fan: press a key or control on / speed / osc (speeds and osc from the learned keys)
  A.auSet("do.0", "irm", "dev"); A.auSet("do.0", "irDev", "34"); eq(r2.do[0], { a: "ir", dev: 34 });
  assert.ok(A.auBlk("do.0", r2.do[0], "do").includes('data-k="irfm"'), "fan: key / control switch");
  A.auSet("do.0", "irfm", "set"); A.auSet("do.0", "ifs", "3"); A.auSet("do.0", "ifo", true); eq(r2.do[0], { a: "ir", dev: 34, set: { on: true, speed: 3, osc: true } });
  A.auSet("do.0", "ifp", ""); eq(r2.do[0].set, { speed: 3, osc: true });
  const hf = A.auBlk("do.0", r2.do[0], "do"); assert.ok(hf.includes('data-k="ifs"') && hf.includes('data-k="ifo"') && hf.includes(">3<"), "fan: controls from caps");
  assert.match(A.auSum("do", r2.do[0]), /Pedestal.*3/, "summary of a fan action");
  A.auSet("do.0", "irfm", "k"); A.auSet("do.0", "irk", "s2"); eq(r2.do[0], { a: "ir", dev: 34, k: "s2" });
  // IR state condition: device -> field -> comparator, with the note about the assumed state
  r2.if = [{ c: "ir" }];
  assert.ok(A.auBlk("if.0", r2.if[0], "if").includes("au-irnote"), "condition: note shown");
  A.auSet("if.0", "icDev", "32"); eq(r2.if[0], { c: "ir", dev: 32, key: "on", eq: true });
  A.auSet("if.0", "icKey", "mode"); eq(r2.if[0], { c: "ir", dev: 32, key: "mode", eq: "off" });
  A.auSet("if.0", "cv", "cool"); A.auSet("if.0", "op", "ne"); eq(r2.if[0], { c: "ir", dev: 32, key: "mode", ne: "cool" });
  A.auSet("if.0", "icKey", "temp"); A.auSet("if.0", "op", "ge"); A.auSet("if.0", "cv", 24); eq(r2.if[0], { c: "ir", dev: 32, key: "temp", ge: 24 });
  const hc = A.auBlk("if.0", r2.if[0], "if"); assert.ok(hc.includes('data-k="icKey"') && !hc.includes('value="swing"') && hc.includes("au-irnote"), "condition: fields from caps");
  A.auSet("if.0", "icDev", "34"); A.auSet("if.0", "icKey", "speed"); eq(r2.if[0], { c: "ir", dev: 34, key: "speed", eq: 1 });
  assert.match(A.auSum("if", r2.if[0]), /Pedestal/, "summary of an ir condition");
  A.auSet("if.0", "icDev", "31"); eq(r2.if[0], { c: "ir" }, "a remote has no state"); }
// regression (owner 2026-12-29): action -> plug -> state, clicking ON/OFF/TOGGLE added rows like {"O":"N"}.
// Audit of EVERY clickable data-v control of every block: a click changes only what it owns, never adds set rows.
{ const attr = (x) => x.replace(/&quot;/g, '"').replace(/&amp;/g, "&").replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&#39;/g, "'");
  const r3 = { id: 90, do: [{ a: "zb", dev: "0x00124b0000000002", set: { state: "ON" } }] }; A.AU.r = r3;
  A.auBlk("do.0", r3.do[0], "do"); await tick();
  for (const w of ["OFF", "TOGGLE", "ON"]) { A.auClick("do.0", "sv", w, "state"); eq(r3.do[0].set, { state: w }, "set row click " + w); }
  A.auClick("do.0", "sv", "ON"); eq(r3.do[0].set, { state: "ON" }, "sv click without its row is ignored");
  let clicks = 0;
  for (const rule of [...ex.rules, r3]) for (const s of Object.keys(A.AU_SEC)) (rule[s] || []).forEach((b0, i) => {
    const html = A.auBlk(s + "." + i, JSON.parse(JSON.stringify(b0)), s);
    const re = /data-sk="([^"]*)"|data-k="([^"]+)" data-v="([^"]*)"/g; let m, sk;
    while ((m = re.exec(html))) {
      if (m[1] !== undefined) { sk = attr(m[1]); continue; }
      const k = m[2], v = JSON.parse(attr(m[3]));
      if (k === "mode" || k === "mv") continue;
      A.AU.r = JSON.parse(JSON.stringify(rule)); const b = A.AU.r[s][i], before = Object.keys(b.set || {});
      A.auClick(s + "." + i, k, v, k === "sv" ? sk : undefined); clicks++;
      const after = Object.keys(A.AU.r[s][i].set || {});
      if (k === "sadd") assert.equal(after.length, before.length + 1, "sadd adds one row");
      else if (b.a === "zb") assert.deepEqual(after, before, `click ${s}:${b.a || b.c || b.t} ${k}=${m[3]} changed set rows`);
      if (k === "sv") assert.deepEqual(A.AU.r[s][i].set[sk], v, "sv click sets its own row");
      assert.ok(!Object.keys(A.AU.r[s][i]).some((x) => x.length === 1 && !/^[actk]$/.test(x)), `click ${k} left a junk key`);
    }
  });
  assert.ok(clicks > 20, "audit saw the click controls"); n += clicks; }
// picking a bool property in a trigger starts with "= first value" (owner: motion -> relay by clicks)
{ const r4 = { id: 91, when: [{ t: "zb", dev: "0x00124b0000000001" }], do: [] }; A.AU.r = r4;
  A.auBlk("when.0", r4.when[0], "when"); await tick();
  A.auSet("when.0", "pk", "occupancy"); eq(r4.when[0], { t: "zb", dev: "0x00124b0000000001", key: "occupancy", eq: true });
  A.auSet("when.0", "pk", "illuminance"); eq(r4.when[0], { t: "zb", dev: "0x00124b0000000001", key: "illuminance", eq: true }, "a number keeps the comparator"); }
// gateway device (component 0.5.0): gw trigger / condition with the standard comparator; trace; condition check
{ const hwRule = { id: 9, name: "Gateway hot", mode: "single", when: [{ t: "gw", key: "temp", cross: 55, dir: "up", for: 60 }, { t: "gw", key: "eth", eq: 0 }, { t: "gw", key: "mqtt" }],
    if: [{ c: "gw", key: "temp2", lt: 40 }, { c: "any", of: [{ c: "mqtt_up", up: true }, { c: "gw", key: "vpn", eq: 1 }] }], do: [{ a: "log", text: "x" }] };
  const orig = JSON.parse(JSON.stringify(hwRule)); A.AU.r = hwRule; A.AU.st = null;
  for (const s of Object.keys(A.AU_SEC)) (hwRule[s] || []).forEach((b, i) => { assert.ok(A.auBlk(s + "." + i, b, s).includes("au-blk")); n++; });
  eq(hwRule, orig, "render keeps the gw blocks");
  const r = A.AU.r = JSON.parse(JSON.stringify(orig));
  A.auClick("when.0", "op", "gt"); eq(r.when[0], { t: "gw", key: "temp", gt: 55, for: 60 }, "gw: comparator keeps the value, cross -> gt drops dir");
  A.auSet("when.0", "cv", 48.5); eq(r.when[0], { t: "gw", key: "temp", gt: 48.5, for: 60 });
  A.auSet("when.1", "key", "wlan"); A.auClick("when.1", "cv", 1); eq(r.when[1], { t: "gw", key: "wlan", eq: 1 }, "gw binary key");
  assert.ok(A.auBlk("when.0", r.when[0], "when").includes("↕"), "gw trigger offers cross");
  assert.ok(!A.auBlk("if.0", r.if[0], "if").includes("↕"), "gw condition: no cross");
  { const b1 = A.auBlk("when.1", r.when[1], "when"); assert.ok(b1.includes("&quot;ne&quot;") && !b1.includes("&quot;gt&quot;"), "binary key: only = and ≠"); }
  assert.match(A.auSum("when", r.when[0]), /bt\.gw temp > 48\.5/, "gw summary");
  assert.ok(A.BLOCKS.when.split(" ").includes("gw") && A.BLOCKS.if.split(" ").includes("gw"), "gw in the picker");
  for (const t of ["button", "temp", "link", "led", "night", "mqtt_reconnect"]) assert.ok(!Object.values(A.BLOCKS).join(" ").split(" ").includes(t), t + " removed");
  // the board list from GET: an absent sensor is not offered
  A.AU.st = { blocks: ["sys"], gw: [{ key: "temp", unit: "°C", num: true }, { key: "eth", bin: true }] };
  const h = A.auBlk("when.0", r.when[0], "when"); assert.ok(h.includes('value="eth"') && !h.includes('value="temp2"'), "gw keys from GET");
  A.AU.st = null;
  // legacy mqtt_conn / mqtt_up are shown as stored (no silent rewrite)
  const leg = { id: 4, when: [{ t: "mqtt_conn", state: "down" }, { t: "net", state: "up" }], if: [{ c: "mqtt_up", up: false }], do: [{ a: "log", text: "y" }] }, l2 = JSON.parse(JSON.stringify(leg));
  A.AU.r = leg; for (const s of Object.keys(A.AU_SEC)) (leg[s] || []).forEach((b, i) => A.auBlk(s + "." + i, b, s)); eq(leg, l2, "legacy blocks unchanged");
  // trace: badges in the list, outlines in the editor
  const t = A.auTrace(orig, { tt: 0, tc: 0 }); assert.ok(t.includes("au-tr-t") && t.includes("au-tr-c"), "trace badges"); assert.equal(A.auTrace(orig, {}), "", "no trace");
  A.AU.ed = 9; A.AU.st = { blocks: ["sys"], rules: [{ id: 9, tt: 1, tc: 1 }] }; A.AU.r = JSON.parse(JSON.stringify(orig));
  assert.ok(A.auBlk("when.1", orig.when[1], "when").includes("au-tt") && !A.auBlk("when.0", orig.when[0], "when").includes("au-tt"), "trigger outline");
  assert.ok(A.auBlk("if.1", orig.if[1], "if").includes("au-tc"), "condition outline");
  // check result: badges for top level and nested conditions
  A.AU.ck = { id: 9, c: [{ i: 0, ok: false, v: "23.4" }, { i: 1, ok: true, of: [{ i: 0, ok: true }, { i: 1, ok: false, v: "47.5" }] }] };
  assert.equal(A.auCkGet("if.0").v, "23.4"); assert.equal(A.auCkGet("if.1.of.1").v, "47.5");
  assert.ok(A.auBlk("if.0", orig.if[0], "if").includes("au-ck text-bg-danger"), "check badge");
  A.AU.ed = null; A.AU.ck = null; A.AU.st = null; }
// an old rules file (before 0.5.0) renders unchanged
{ const old = { id: 3, name: "Old", when: [{ t: "boot" }, { t: "heap", lt: 20480 }], if: [{ c: "mqtt_up", up: true }], do: [{ a: "log", text: "x" }, { a: "restart" }] }, o2 = JSON.parse(JSON.stringify(old));
  A.AU.r = old; for (const s of Object.keys(A.AU_SEC)) (old[s] || []).forEach((b, i) => A.auBlk(s + "." + i, b, s)); eq(old, o2, "old file unchanged"); }
console.log(`automation_roundtrip: ok (${n} block renders, ${ex.rules.length} rules unchanged, edit checks ok)`);
