// Automations without hardware: /api/automation* and the SSE events automation_log, automation_state (contract: xzg_automation_component/SCHEMA.md §9, C5).
// Rules start from managed_components/xyzroe__xzg_automation_component/schema/example.json. POSTs without "X-XZG: 1" get 403 like the firmware.
// AU_SAFE=1: safe mode, AU_SUSPECT=N, AU_NOZB=1: -minimal build (no "zb" block, zbActive false),
// AU_NOBLE=1: no BLE parser, AU_NOCLOCK=1: clock not synced, AU_EMPTY=1: no rules.
// AU_GW="temp,eth,wlan,ap,mqtt,vpn": gateway properties of this board (default: all but temp2); AU_NOGW=1: older firmware without the "gw" list.
// Rule 9 (gateway device) is added when the example lacks it; it carries a trace (tt/tc).
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const E = process.env;
// AU_EXAMPLE=<path>: another example.json (e.g. a component checkout); else the managed component, else the sibling checkout
const EX = [E.AU_EXAMPLE, "../../../managed_components/xyzroe__xzg_automation_component/schema/example.json", "../../../../xzg_automation_component/schema/example.json"]
  .filter(Boolean).map((x) => path.resolve(path.dirname(fileURLToPath(import.meta.url)), x)).find((x) => fs.existsSync(x)) || "";
const TAGS = {
  when: ["zb", "zb_action", "zb_avail", "zb_net", "ble", "ir", "radio", "mqtt", "time", "every", "boot", "net", "mqtt_conn", "heap", "rule", "gw"],
  if: ["zb", "zb_online", "ble", "ir", "time", "days", "var", "rule_on", "mqtt_up", "gw", "any", "not"],
  do: ["zb", "ir", "ble", "mqtt", "radio_reset", "wait", "var", "rule", "log", "restart"],
};
TAGS.else = TAGS.do;
// "bleProps" of GET /api/automation: index = the numeric "prop" of ble triggers/conditions (ble_props.h X-macro order, 0 = none).
// AU_NOBLE=1: firmware without the BLE parser (no "ble" block, bleProps []).
const BLE_PROPS = ["", ..."temperature,humidity,battery,voltage,pressure,illuminance,moisture,conductivity,weight,impedance,body_fat,dew_point,count,energy,power,current,pm25,pm10,co2,tvoc,formaldehyde,rotation,distance,duration,speed,acceleration,gyroscope,uv_index,volume,volume_storage,volume_flow_rate,gas,water,direction,precipitation,rotational_speed,light_level,frequency,progress,consumable,channel,settings_revision,device_type_id,major,minor,tx_power,uptime,adv_count,rssi,generic,power_on,opening,battery_low,battery_charging,carbon_monoxide,cold,connectivity,door,garage_door,gas_detected,heat,light,unlocked,water_leak,motion,moving,occupancy,plug,presence,problem,running,safety,smoke,sound,tamper,vibration,window,button,dimmer,command,text,raw,url,uuid,timestamp,firmware".split(",")];
const KEY = { when: "t", if: "c", do: "a", else: "a" };
const BIT = (t) => (t.startsWith("zb") ? "zb" : /^mqtt/.test(t) ? "mqtt" : t === "radio_reset" ? "radio" : t === "restart" ? "sys" : ["ble", "ir", "radio"].includes(t) ? t : null);
const HW_RULE = { id: 9, name: "Gateway hot", mode: "single",
  when: [{ t: "gw", key: "temp", cross: 55, dir: "up", for: 60 }, { t: "gw", key: "eth", eq: 0 }, { t: "gw", key: "mqtt" }],
  if: [{ c: "gw", key: "temp2", lt: 40 }, { c: "any", of: [{ c: "gw", key: "mqtt", eq: 1 }, { c: "days", days: 31 }] }],
  do: [{ a: "log", text: "gateway {{key}} {{val}}" }] };
const GW_VAL = { temp: "47.5", temp2: "23.4", eth: "1", wlan: "0", ap: "0", mqtt: "1", vpn: "0" };

export function createAutomationMock() {
  const blocks = ["zb", "ble", "ir", "radio", "mqtt", "sys"].filter((b) => !(E.AU_NOZB && b === "zb") && !(E.AU_NOBLE && b === "ble"));
  const gwHas = (E.AU_GW || "temp,eth,wlan,ap,mqtt,vpn").split(",");
  const gw = Object.keys(GW_VAL).filter((k) => gwHas.includes(k)).map((key) => (/^temp/.test(key) ? { key, unit: "°C", num: true } : { key, bin: true }));
  const bleProps = blocks.includes("ble") ? BLE_PROPS : [];
  const limits = { rules: 16, trig: 4, cond: 4, act: 8, els: 4, file: 8192, topic: 96, payload: 128 };
  let file = E.AU_EMPTY ? { v: 1, rules: [] } : EX ? JSON.parse(fs.readFileSync(EX, "utf8")) : { v: 1, rules: [{ id: 1, name: "Boot log", when: [{ t: "boot" }], do: [{ a: "log", text: "up" }] }] };
  if (!E.AU_EMPTY && !file.rules.some((r) => r.id === HW_RULE.id)) file.rules.push(JSON.parse(JSON.stringify(HW_RULE)));
  const st = { on: true, safe: !!E.AU_SAFE, suspect: +(E.AU_SUSPECT || 0), running: false, zbActive: !E.AU_NOZB, lat: 50.45, lon: 30.52, tune: { rateN: 10, rateWin: 10, rateOff: 60, cap: 20, delay: 60 }, drops: 0, clock: !E.AU_NOCLOCK };
  const now = () => Math.floor(Date.now() / 1000);
  const runs = new Map(file.rules.map((r, i) => [r.id, { runs: 3 * i + (r.on === false ? 0 : 2), last: r.on === false ? 0 : now() - 600 * (i + 1), res: ["ok", "cond", "ok", "rate", ""][i] || "" }]));
  if (runs.has(HW_RULE.id)) runs.set(HW_RULE.id, { runs: 4, last: now() - 120, res: "cond", tt: 0, tc: 0 }); // board temperature fired, the 1-Wire condition was false
  const log = ["0 r1 trigger zb occupancy=true", "0 r1 ok", "0 r2 cond false -> else", "0 r4 rate"].map((l) => l.replace(/^0/, String(now() - 900)));
  const clients = new Set();
  const send = (ev, d) => clients.forEach((c) => c.write(`event: ${ev}\ndata: ${JSON.stringify(d)}\n\n`));
  setInterval(() => { // a live line now and then
    const r = file.rules.find((x) => x.on !== false);
    if (!r || !st.on || st.safe) return;
    const x = runs.get(r.id) || {}; runs.set(r.id, { runs: (x.runs || 0) + 1, last: now(), res: "ok" });
    const tt = r.when && r.when.length > 1 ? 1 : 0; runs.set(r.id, { ...runs.get(r.id), tt });
    runs.set(r.id, { ...runs.get(r.id), run: 1 }); send("automation_state", { id: r.id, run: 1, tt }); // a rule with a wait: "running" first (engine PR #15)
    setTimeout(() => { const y = runs.get(r.id) || {}; delete y.run; const l = `${now()} r${r.id} ok`; log.push(l); send("automation_log", l); send("automation_state", { id: r.id, res: "ok", tt }); }, 4000).unref();
  }, 15000).unref();

  // a small part of the firmware parser: enough to show C5 errors with their path in the UI
  function check(f) {
    if (!f || typeof f !== "object" || !Array.isArray(f.rules)) return { err: "json", path: "", msg: "not a rules file" };
    if (f.v !== 1) return { err: "version", path: "v" };
    if (JSON.stringify(f).length > limits.file) return { err: "limit", path: "" };
    if (f.rules.length > limits.rules) return { err: "limit", path: "rules" };
    const ids = new Set();
    for (const [i, r] of f.rules.entries()) {
      const p = `rules[${i}]`;
      if (!Number.isInteger(r.id) || r.id < 1 || r.id > 255) return { err: "field", path: p + ".id" };
      if (ids.has(r.id)) return { err: "dup_id", path: p + ".id" };
      ids.add(r.id);
      if (r.name && r.name.length > 24) return { err: "field", path: p + ".name" };
      for (const [s, n] of [["when", limits.trig], ["if", limits.cond], ["do", limits.act], ["else", limits.els]]) {
        const l = r[s] || [];
        if ((s === "when" || s === "do") && !l.length) return { err: "field", path: `${p}.${s}` };
        if (l.length > n) return { err: "limit", path: `${p}.${s}` };
        for (const [j, b] of l.entries()) {
          const t = b[KEY[s]], bp = `${p}.${s}[${j}]`;
          if (!TAGS[s].includes(t)) return { err: "unknown_block", path: bp, msg: String(t) };
          if (BIT(t) && !blocks.includes(BIT(t))) return { err: "unsupported", path: bp };
          if (t === "ir" && s === "if") { // IR state condition (component v0.3.0): dev + key + comparator, no chg/cross
            if (!Number.isInteger(b.dev) || b.dev < 1 || b.dev > 65535) return { err: "field", path: bp + ".dev" };
            if (!["on", "mode", "temp", "fan", "swing", "speed", "osc"].includes(b.key)) return { err: "field", path: bp + ".key" };
            if (!["eq", "ne", "lt", "gt", "le", "ge"].some((k) => k in b)) return { err: "field", path: bp + ".eq" };
          } else if (t === "ir" && s !== "when" && b.dev !== undefined) { // IR virtual device (component v0.2.0): dev + k or set
            if (!Number.isInteger(b.dev) || b.dev < 1 || b.dev > 65535 || "preset" in b || "code" in b) return { err: "field", path: bp + ".dev" };
            if (("k" in b) === ("set" in b) || ("k" in b && !/^[a-z0-9_]{1,16}$/.test(b.k))) return { err: "field", path: bp + ".k" };
            if ("set" in b && (typeof b.set !== "object" || !b.set || !Object.keys(b.set).length || Object.keys(b.set).some((x) => !["on", "mode", "temp", "fan", "swing", "speed", "osc"].includes(x))))
              return { err: "field", path: bp + ".set" };
          } else if (b.dev !== undefined && !/^(0x[0-9a-fA-F]{16}|group_\d{1,5})$/.test(b.dev)) return { err: "field", path: bp + ".dev" };
          if (b.mac !== undefined && !/^([0-9a-f]{2}:){5}[0-9a-f]{2}$/i.test(b.mac)) return { err: "field", path: bp + ".mac" };
          if ((t === "ble" && s !== "do") && !(Number.isInteger(b.prop) && b.prop >= 1 && b.prop < BLE_PROPS.length)) return { err: "field", path: bp + ".prop" };
          for (const k of ["lt", "gt", "le", "ge", "cross"]) if (k in b && typeof b[k] !== "number") return { err: "type", path: `${bp}.${k}` };
          if (t === "gw" && !Object.keys(GW_VAL).includes(b.key)) return { err: typeof b.key === "string" || b.key === undefined ? "field" : "type", path: bp + ".key" };
          if (t === "wait" && !(b.s >= 1 && b.s <= 86400)) return { err: "field", path: bp + ".s" };
          if (t === "every" && !(b.s >= 10 && b.s <= 86400)) return { err: "field", path: bp + ".s" };
        }
      }
    }
    return null;
  }

  return {
    root: () => ({ auEnbl: st.on }), // #363: the engine switch in the root status (Settings > Modules)
    attachSse(res) { clients.add(res); res.on("close", () => clients.delete(res)); },
    handle(req, res, u) {
      if (u.pathname !== "/api/automation" && !u.pathname.startsWith("/api/automation/")) return false;
      const out = (code, o, type = "application/json") => { res.writeHead(code, { "Content-Type": type, "Cache-Control": "no-store" }); res.end(typeof o === "string" ? o : JSON.stringify(o)); };
      const ep = u.pathname.slice("/api/automation".length);
      if (req.method === "GET") {
        if (ep === "") return out(200, { ...st, limits, blocks, ...(E.AU_NOGW ? {} : { gw }), bleProps, rules: file.rules.map((r) => ({ id: r.id, name: r.name || "", on: r.on !== false, ...(runs.get(r.id) || { runs: 0, last: 0, res: "" }) })) }), true;
        if (ep === "/rules") return out(200, file), true;
        if (ep === "/log") return out(200, log.slice(-50).join("\n"), "text/plain"), true;
        if (ep === "/check") { // GET ?id=N: conditions evaluated now (SCHEMA C6)
          const id = +u.searchParams.get("id"), r = file.rules.find((x) => x.id === id);
          if (!(id >= 1 && id <= 255)) return out(400, { err: "field", path: "id" }), true;
          if (!r) return out(404, { err: "field", path: "id" }), true;
          if (!st.on || st.safe) return out(409, { err: "off" }), true;
          const ev = (b, i) => {
            const o = { i, ok: true };
            if (b.c === "gw") { // absent sensor: no value, false
              const x = gw.find((g) => g.key === b.key), op = ["eq", "ne", "gt", "lt", "ge", "le"].find((k) => k in b), v = x ? +GW_VAL[b.key] : null;
              if (v === null) o.ok = false;
              else { o.v = GW_VAL[b.key]; o.ok = !op || { eq: v == b.eq, ne: v != b.ne, gt: v > b.gt, lt: v < b.lt, ge: v >= b.ge, le: v <= b.le }[op]; }
            }
            else if (b.c === "var") { o.v = "3"; o.ok = i % 2 === 0; }
            else if (b.c === "zb" || b.c === "ble") { o.v = "21.5"; o.ok = i % 2 === 0; }
            else if (b.c === "any") { o.of = (b.of || []).map(ev); o.ok = o.of.some((x) => x.ok); }
            else if (b.c === "not") { o.of = b.of ? [ev(b.of, 0)] : []; o.ok = !(o.of[0] || {}).ok; }
            return o;
          };
          return out(200, { id, c: (r.if || []).map(ev) }), true;
        }
        return out(404, { err: "field", path: "" }), true;
      }
      let body = "";
      req.on("data", (c) => (body += c));
      req.on("end", () => {
        if (req.headers["x-xzg"] !== "1") return out(403, { err: "forbidden" });
        let b;
        try { b = JSON.parse(body); } catch (e) { return out(400, { err: "json", path: "" }); }
        const rule = (id) => file.rules.find((r) => r.id === id);
        if (ep === "/rules" || ep === "/check") {
          const e = check(b);
          if (e) return out(400, e);
          if (ep === "/rules") { file = b; for (const r of b.rules) if (!runs.has(r.id)) runs.set(r.id, { runs: 0, last: 0, res: "" }); }
          return out(200, { ok: true });
        }
        if (ep === "/run" || ep === "/rule") {
          const r = rule(b.id);
          if (!r) return out(404, { err: "field", path: "id" });
          if (ep === "/rule") { r.on = !!b.on; return out(200, { ok: true }); }
          if (!st.on || st.safe) return out(409, { err: "off" });
          const x = runs.get(r.id) || {}; runs.set(r.id, { runs: (x.runs || 0) + 1, last: now(), res: "ok" });
          const l = `${now()} r${r.id} run (manual)`; log.push(l); send("automation_log", l); send("automation_state", { id: r.id, res: "ok" });
          return out(200, { ok: true });
        }
        if (ep === "/cfg") {
          const lim = { rateN: [1, 100], rateWin: [1, 255], rateOff: [1, 3600], cap: [1, 100], delay: [10, 600] };
          for (const [k, [lo, hi]] of Object.entries(lim)) if (k in b && !(Number.isInteger(b[k]) && b[k] >= lo && b[k] <= hi)) return out(400, { error: "field", path: k });
          for (const k of ["on", "lat", "lon"]) if (k in b) st[k] = b[k];
          for (const k of Object.keys(lim)) if (k in b) st.tune[k] = b[k];
          return out(200, { ok: true });
        }
        if (ep === "/safe") { st.safe = false; st.suspect = 0; return out(200, { ok: true }); }
        out(404, { err: "field", path: "" });
      });
      return true;
    },
  };
}
