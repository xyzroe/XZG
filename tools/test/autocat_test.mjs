// Test of websrc/js/autocat.js (device catalog of the automation editor) against the devserver mocks, no browser and no device:
//   node tools/test/autocat_test.mjs
// Loads ui.js, zigbee.js, ble.js, ir.js and autocat.js into one VM context (like loader.html), serves fetch() from tools/web/mocks/*.mjs.
// Checks the frozen contract of PLAN.md §3, then a -minimal like firmware (no zb block) and a firmware with every API failing.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { fileURLToPath } from "node:url";
import { auExample } from "./au_example.mjs";

process.env.AU_EXAMPLE = auExample();   // a fresh checkout has neither managed_components nor a sibling checkout
const root = path.join(path.dirname(fileURLToPath(import.meta.url)), "..", "..");
let fails = 0;
const ok = (c, m) => { if (!c) { fails++; console.error("FAIL:", m); } };

async function mocks(env) {
  const keep = { ...process.env };
  Object.assign(process.env, env);
  const q = "?t=" + Math.random(); // a fresh module instance per firmware (env is read at creation)
  const [{ createZigbeeMock }, { createBleMock }, { createIrMock }, { createAutomationMock }] = await Promise.all(
    ["zigbee", "ble", "ir", "automation"].map((n) => import(path.join(root, "tools/web/mocks", n + ".mjs") + q)));
  const all = [createAutomationMock(), createBleMock(), createIrMock(), ...(env.AU_NOZB ? [] : [createZigbeeMock()])];
  process.env = keep;
  return all;
}

function fetcher(list, log) {
  return (url) => new Promise((resolve) => {
    const u = new URL(url, "http://gw");
    log.push(u.pathname + u.search);
    let code = 404, body = "";
    const res = { writeHead(c) { code = c; return res; }, setHeader() {}, end(b) { body = b || ""; resolve({ ok: code < 300, status: code, json: async () => JSON.parse(body) }); }, write() {}, on() {} };
    const req = { method: "GET", url: u.pathname + u.search, headers: {}, on() { return req; } };
    for (const m of list) if (m.handle(req, res, u)) return;
    res.writeHead(404).end("{}");
  });
}

function page(fetch) {
  const any = new Proxy(function () {}, { get: (t, k) => (k === Symbol.toPrimitive ? () => "" : any), apply: () => any, construct: () => any });
  const ctx = vm.createContext({
    console, fetch, URL, setTimeout, clearTimeout, setInterval: () => 0, clearInterval() {}, Promise, Map, Set, JSON, Math, Date, Intl,
    i18next: { t: (k, o) => (o && o.defaultValue !== undefined ? o.defaultValue : Array.isArray(k) ? k[0] : k), language: "en", on() {} },
    $: any, jQuery: any, document: any, window: any, localStorage: { getItem: () => null, setItem() {} }, sessionStorage: { getItem: () => null, setItem() {} },
    navigator: { language: "en" }, location: { pathname: "/" }, EventSource: any, Image: any, CSS: any, matchMedia: () => ({ matches: false, addEventListener() {} }),
  });
  ctx.globalThis = ctx;
  for (const f of ["ui", "zigbee", "ble", "ir", "autocat"]) vm.runInContext(fs.readFileSync(path.join(root, "websrc/js", f + ".js"), "utf8"), ctx, { filename: f + ".js" });
  return ctx;
}
const run = (ctx, code) => vm.runInContext(code, ctx);

// ---- full firmware ----
{
  const log = [], ctx = page(fetcher(await mocks({}), log));
  const A = await run(ctx, "aucLoad()");
  ok(A === run(ctx, "AUC"), "aucLoad returns AUC");
  for (const k of ["zb", "grp", "ble", "irDev", "irPre", "irProto", "bleProps", "rules", "vars"]) ok(Array.isArray(A[k]), "AUC." + k + " is a list");
  const plug = A.zb.find((d) => d.name === "Kitchen plug");
  ok(plug && plug.id === "0x00124b0001020301" && plug.online === true && plug.group === false && /TRADFRI/.test(plug.sub), "zigbee plug: " + JSON.stringify(plug));
  ok(A.zb.some((d) => d.name === "Cellar thermometer" && d.online === false), "offline zigbee device marked");
  ok(A.zb.every((d) => /^0x[0-9a-f]{16}$/.test(d.id)), "zigbee ids are 0x + 16 hex");
  ok(A.grp.length === 2 && A.grp[0].id === "group_3" && A.grp[0].name === "Living room" && A.grp[0].group === true, "groups: " + JSON.stringify(A.grp));
  ok(A.ble.some((d) => d.id === "A4:C1:38:00:00:01" && d.name === "Kitchen" && d.sub === "LYWSD03MMC"), "ble device");
  ok(A.irPre.some((p) => p.id === 1 && p.name === "TV power"), "ir presets");
  ok(A.irProto.includes("NEC") && A.irProto.includes("Coolix"), "ir protocols: " + A.irProto);
  const tv = A.irDev.find((d) => d.id === 31), ac = A.irDev.find((d) => d.id === 32), off = A.irDev.find((d) => d.id === 33);
  const fan = A.irDev.find((d) => d.id === 34);
  ok(tv && tv.kind === "remote" && tv.ok && tv.keys.some((k) => k.k === "power" && k.preset === "TV power" && k.label) && tv.keys.some((k) => k.k === "c1"), "ir remote: all keys, labels, preset names: " + JSON.stringify(tv && tv.keys.slice(0, 2)));
  ok(ac && ac.ok && ac.caps && ac.caps.modes.includes("cool") && ac.caps.tmax === 30 && ac.caps.fans.includes("high") && !ac.keys.length, "ir ac with a model: caps of the model (G2)");
  ok(off && off.ok && off.caps.modes[0] === "off" && off.caps.modes.includes("heat") && off.caps.temps.join() === "21,22,24,26" && off.caps.fans.join() === "auto,low" && !off.caps.swings.length, "ir ac learned: caps from its keys " + JSON.stringify(off && off.caps));
  ok(fan && fan.ok && fan.kind === "fan" && ["power", "s1", "osc", "c1"].every((k) => fan.keys.some((x) => x.k === k)), "ir fan keys");
  ok(A.bleProps[0] === "" && A.bleProps[1] === "temperature" && A.bleProps[2] === "humidity", "bleProps index = prop id");
  ok(A.rules.length >= 5 && A.rules[0].id === 1 && A.rules[0].name, "rules");
  ok(A.vars.includes("away") && A.vars.includes("presses"), "vars: " + A.vars);
  ok(run(ctx, "aucName('0x00124B0001020301')") === "Kitchen plug" && run(ctx, "aucName('a4:c1:38:00:00:01')") === "Kitchen" && run(ctx, "aucName('group_5')") === "Hallway", "aucName");
  ok(run(ctx, "aucName('0x0000000000000000')") === null && run(ctx, "aucName(31)") === "Living room TV", "aucName unknown / ir");

  const n = log.length;
  await run(ctx, "aucLoad()");
  ok(log.length === n, "cached within 60 s");

  const P = (id, m) => run(ctx, `aucProps(${JSON.stringify(id)}, "${m}")`);
  const has = (l, k) => l.find((p) => p.key === k);
  let r = await P("0x00124b0001020301", "read"), w = await P("0x00124b0001020301", "write");
  ok(has(r, "status")?.kind === "bool" && has(w, "status")?.opts.includes("toggle"), "plug status read/write");
  ok(has(w, "powerOnStatus")?.kind === "enum" && has(w, "powerOnStatus").opts.includes("previous"), "plug powerOnStatus enum: " + JSON.stringify(has(w, "powerOnStatus")));
  ok(!has(r, "linkQuality"), "no linkQuality");
  w = await P("0x00124b0001020303", "write");
  ok(has(w, "level")?.kind === "num" && has(w, "level").max === 254 && has(w, "colorTemperature") && has(w, "color")?.kind === "color", "rgb light: " + w.map((p) => p.key));
  r = await P("0x00124b0001020308", "read"); w = await P("0x00124b0001020308", "write");
  ok(has(w, "systemMode")?.kind === "enum" && has(w, "systemMode").opts.includes("heat") && has(w, "systemMode").words.heat, "thermostat systemMode");
  ok(has(w, "targetTemperature")?.kind === "num" && has(w, "targetTemperature").max === 35 && has(w, "targetTemperature").unit === "°C", "thermostat target: " + JSON.stringify(has(w, "targetTemperature")));
  ok(has(r, "temperature") && !has(w, "temperature") && has(r, "battery")?.kind === "num", "thermostat read-only temperature");
  w = await P("0x00124b0001020307", "write");
  ok(has(w, "cover")?.opts.includes("stop") && has(w, "position")?.max === 100, "cover");
  r = await P("0x00124b000102030a", "read");
  ok(has(r, "contact")?.kind === "bool" && has(r, "contact").words.true, "door contact: " + JSON.stringify(has(r, "contact")));
  r = await P("0x00124b000102030b", "read");
  ok(has(r, "occupancy")?.kind === "bool" && has(r, "illumination")?.kind === "enum", "motion + illuminance");
  r = await P("0x00124b000102030d", "read");
  ok(has(r, "action")?.kind === "event" && has(r, "action").opts.includes("doubleClick"), "button action event: " + JSON.stringify(has(r, "action")));
  ok((await P("0x00124b000102030d", "write")).length === 0, "button has nothing writable");
  r = await P("0x7c2c67fffe5890b4", "read");
  ok(has(r, "co2")?.kind === "num" && has(r, "status"), "device without exposes: " + r.map((p) => p.key));
  ok((await P("0x00124b00ffffffff", "read")).length === 0, "unknown device: []");
  w = await P("group_3", "write");
  ok(has(w, "status") && (await P("group_3", "read")).length === 0, "group write list: " + w.map((p) => p.key));
  r = await P("A4:C1:38:00:00:01", "read");
  ok(has(r, "temperature")?.prop === 1 && has(r, "temperature").inst === 1 && has(r, "temperature").unit === "°C" && has(r, "humidity")?.prop === 2, "ble props: " + JSON.stringify(r[0]));
  r = await P("A4:C1:38:00:00:03", "read");
  ok(has(r, "button_2")?.inst === 2 && has(r, "button_2").kind === "event" && has(r, "button_2").opts.includes("double_press"), "ble 2nd button instance");
  w = await P("A4:C1:38:00:00:01", "write");
  ok(w.length === 1 && w[0].key === "enabled", "ble write = enabled");
  ok(run(ctx, "aucWord('0x00124b000102030a','contact',true)") && run(ctx, "aucWord('A4:C1:38:00:00:01','temperature',21.5)").includes("21"), "aucWord");
  ok((await P("bogus", "read")).length === 0, "bad id: []");
}

// ---- minimal firmware: no zigbee (no zb block, /api/zigbee/* 404) and no BLE parser ----
{
  const log = [], ctx = page(fetcher(await mocks({ AU_NOZB: "1", AU_NOBLE: "1" }), log));
  const A = await run(ctx, "aucLoad()");
  ok(A.zb.length === 0 && A.grp.length === 0 && A.bleProps.length === 0 && A.ble.length === 0, "minimal: zb [] ble []");
  ok(!log.some((u) => u.startsWith("/api/zigbee") || u.startsWith("/api/ble")), "minimal: no zigbee/ble requests: " + log);
  ok(A.irPre.length > 0 && A.rules.length > 0, "minimal: ir + rules still there");
  ok((await run(ctx, "aucProps('0x00124b0001020301','read')")).length === 0, "minimal: props []");
}

// ---- every API fails ----
{
  const ctx = page(() => Promise.reject(new Error("offline")));
  const A = await run(ctx, "aucLoad(true)");
  ok(["zb", "grp", "ble", "irDev", "irPre", "irProto", "bleProps", "rules", "vars"].every((k) => Array.isArray(A[k]) && !A[k].length), "offline: empty lists, no throw");
  ok((await run(ctx, "aucProps('A4:C1:38:00:00:01','read')")).length === 0 && run(ctx, "aucName('x')") === null, "offline: props/name");
}

if (fails) { console.error(fails + " failed"); process.exit(1); }
console.log("OK: autocat");
process.exit(0);
