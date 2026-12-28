// Round trip of the automation editor (websrc/js/automation.js) without a browser:
// every block of xzg_automation_component/schema/example.json is rendered (all controls of the editor) and the rule
// must stay deep-equal (render never writes); then edits through auSet touch only the keys they own.
// usage: node tools/test/automation_roundtrip.mjs [example.json]
import fs from "node:fs"; import vm from "node:vm"; import path from "node:path"; import assert from "node:assert/strict";
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), "../..");
const exf = process.argv[2] || [path.join(root, "managed_components/xyzroe__xzg_automation_component/schema/example.json"), path.join(root, "../xzg_automation_component/schema/example.json")].find(fs.existsSync);
if (!exf) { console.log("SKIP: example.json not found (build once to fetch managed_components)"); process.exit(0); }
const ex = JSON.parse(fs.readFileSync(exf, "utf8"));
const ctx = { console, i18next: { t: (k, o) => (o && o.defaultValue) || k, language: "en" }, document: { activeElement: {}, getElementById: () => null }, $: () => ({}), setTimeout, Promise, module: { exports: {} } };
ctx.window = ctx; vm.createContext(ctx);
for (const f of ["ui.js", "automation.js"]) vm.runInContext(fs.readFileSync(path.join(root, "websrc/js", f), "utf8").replace(/^const /gm, "var ").replace(/^let /gm, "var "), ctx, { filename: f });
const A = ctx.module.exports;
// catalog stub with the frozen contract of PLAN.md §3
vm.runInContext(`var AUC = { zb: [{ id: "0x00124b0000000001", name: "Hall motion", online: true }, { id: "0x00124b0000000002", name: "Hall lamp", online: true }], grp: [{ id: "group_5", name: "Living", group: true }],
  ble: [{ id: "A4:C1:38:00:00:01", name: "Fridge" }], irDev: [{ id: 31, name: "TV", kind: "remote", keys: [{ k: "power", label: "Power", preset: "tv_power" }], ok: true }], irPre: [{ id: 1, name: "tv_power" }, { id: 2, name: "soundbar_on" }],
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
console.log(`automation_roundtrip: ok (${n} block renders, ${ex.rules.length} rules unchanged, edit checks ok)`);
