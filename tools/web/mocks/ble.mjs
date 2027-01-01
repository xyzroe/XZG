// Bluetooth without hardware: page 12, param=ble, /api/ble/* and the SSE events ble_status, ble_dev (contract: docs/BLE_INTERFACES.md of
// xzg_ble_component). XZG_BLE_MODE=off|proxy|parse (default parse); saving the settings on the page changes it, too.
// XZG_BLE_PARSE=0 = firmware built without the parser. XZG_BLE_ERR=restart (saved, not started yet)|noMem|scan|noStorage. XZG_BLE_EMPTY=1: no
// devices. XZG_BLE_ALL=1: + devices with every value of ble_props.h.
const ENV = process.env, PARSE = ENV.XZG_BLE_PARSE !== "0", ERR = ENV.XZG_BLE_ERR || "", MAX = 32;
const v = (p, k, x, u, i = 1) => ({ p, i, k, v: x, ...(u && { u }) });
const num = (p, x, u, i) => v(p, "num", x, u, i), bin = (p, x, i) => v(p, "bin", x, "", i), ev = (p, i) => v(p, "event", null, "", i);
const EVENTS = ["press", "double_press", "long_press", "hold_press", "hold_release"];
const dev = (n, name, fmt, model, vals, o = {}) => ({ mac: "A4:C1:38:00:00:" + n.toString(16).toUpperCase().padStart(2, "0"), name, fmt, model, enabled: true, online: true, enc: "none", key: false, rssi: -50 - ((n * 7) % 45), age: n % 9, vals, ...o });
const DEVICES = () => [
  dev(1, "Kitchen", "pvvx", "LYWSD03MMC", [num("temperature", 21.43, "°C"), num("humidity", 48.2, "%"), num("battery", 87, "%"), num("voltage", 2.96, "V")]),
  dev(2, "Front door", "bthome", "", [bin("door", true), ev("button"), num("illuminance", 312.5, "lx"), num("battery", 64, "%")]),
  dev(3, "Bedside remote", "bthome", "", [ev("button"), ev("button", 2), v("dimmer", "event", null), num("battery", 12, "%")]),
  dev(4, "Ficus", "mibeacon", "HHCCJCY01", [num("temperature", 19.8, "°C"), num("moisture", 23, "%"), num("conductivity", 412, "μS/cm"), num("illuminance", 1840, "lx"), v("firmware", "ver", "3.2.1")]),
  dev(5, "Bathroom scale", "scale2", "", [num("weight", 72.35, "kg"), num("impedance", 498, "Ω"), num("body_fat", 18.4, "%")], { body: { height: 180, born: 1985, sex: "m" } }),
  dev(6, "Hallway motion", "mibeacon", "MJYD02YLA", [], { enc: "need" }),
  dev(7, "Cellar", "bthome", "", [num("temperature", null, "°C"), num("humidity", null, "%")], { enc: "bad", key: true }),
  dev(8, "Washing machine", "bthome", "", [bin("water_leak", true), bin("battery_low", true), num("temperature", 17.2, "°C")], { enc: "ok", key: true }),
  dev(9, "Car keys", "itag", "", [bin("presence", false)], { rssi: -97, age: 5400 }),
  dev(10, "Office beacon", "ibeacon", "", [bin("presence", true), num("distance", 2.4, "m"), v("uuid", "text", "f7826da6-4fa2-4e98-8024-bc5b71e0893e"), num("major", 40123), num("minor", 7), num("tx_power", -59, "dBm")]),
  dev(11, "Museum", "eddystone", "", [bin("presence", true), v("url", "text", "https://example.com/a"), num("adv_count", 73211), num("uptime", 86400.5, "s")]),
  dev(12, "Greenhouse", "bthome", "", [num("temperature", 28.61, "°C"), num("temperature", 31.02, "°C", 2), num("co2", 940, "ppm"), num("pressure", 1008.83, "hPa"), v("timestamp", "time", "2026-12-27T08:15:00Z"), num("pm25", 6, "μg/m³")]),
  dev(13, "Attic", "atc", "", [num("temperature", 4.2, "°C"), num("humidity", 71, "%"), num("battery", 41, "%")], { online: false, age: 12600 }),
  dev(14, "Garage", "bthome1", "", [bin("garage_door", false), num("temperature", 9.1, "°C")], { enabled: false, online: false, rssi: null, age: null }),
];
const NEARBY = () => [
  dev(32, "ATC_010203", "pvvx", "LYWSD03MMC", [num("temperature", 22.1, "°C"), num("humidity", 45.3, "%"), num("battery", 91, "%")]),
  dev(33, "", "mibeacon", "LYWSD03MMC", [], { enc: "need" }),
  dev(34, "MIBFS", "scale2", "", [num("weight", 68.9, "kg"), num("impedance", 512, "Ω")]),
  dev(35, "SBMO-003Z", "bthome", "", [bin("motion", true), num("illuminance", 40, "lx"), num("battery", 100, "%")]),
  dev(36, "Forerunner <245>", "generic", "", []),
  dev(37, "", "ibeacon", "", [num("major", 1), num("minor", 2), num("distance", 5.1, "m")]),
];
// every row of ble_props.h: kind, then "name unit"
const ALL = { num: ["temperature °C", "humidity %", "voltage V", "pressure hPa", "illuminance lx", "moisture %", "conductivity μS/cm", "weight kg", "impedance Ω", "body_fat %", "dew_point °C", "count", "energy kWh", "power W", "current A", "pm25 μg/m³", "pm10 μg/m³", "co2 ppm", "tvoc μg/m³", "formaldehyde mg/m³", "rotation °", "distance m", "duration s", "speed m/s", "acceleration m/s²", "gyroscope °/s", "uv_index", "volume L", "volume_storage L", "volume_flow_rate m³/h", "gas m³", "water L", "direction °", "precipitation mm", "rotational_speed rpm", "light_level", "frequency Hz", "progress %", "consumable %", "channel", "settings_revision", "device_type_id", "major", "minor", "tx_power dBm", "uptime s", "adv_count"],
  bin: ["generic", "power_on", "opening", "battery_charging", "carbon_monoxide", "cold", "connectivity", "door", "garage_door", "gas_detected", "heat", "light", "unlocked", "water_leak", "motion", "moving", "occupancy", "plug", "presence", "problem", "running", "safety", "smoke", "sound", "tamper", "vibration", "window"],
  event: ["button", "dimmer", "command"], text: ["text", "raw", "url", "uuid"], time: ["timestamp"], ver: ["firmware"] };
const allDevices = () => {
  const list = Object.entries(ALL).flatMap(([k, l]) => l.map((x, i) => { const [p, u] = x.split(" "); return v(p, k, { num: 1234.5 / (i + 1), bin: i % 2 === 0, event: "press", text: "abc", time: "2026-12-27T08:15:00Z", ver: "1.2.3" }[k], u); }));
  return Array.from({ length: Math.ceil(list.length / 16) }, (x, i) => dev(64 + i, "All values " + (i + 1), "bthome", "", list.slice(i * 16, i * 16 + 16)));
};
const CODES = { notFound: 404, unknownCmd: 404, exists: 409, full: 409, notRunning: 409, tooLong: 413, noStorage: 507, noMem: 500 };
export function createBleMock() {
  const cfg = { bleRole: { off: 0, proxy: 1 }[ENV.XZG_BLE_MODE] ?? (PARSE ? 2 : 1), bleParse: PARSE, bleAvail: 30, blePubInt: 10, bleKey: "", bleMode: 0, bleScanInt: 100, bleScanWin: 50, bleMaxConn: 3, bleMaxCli: 2, bleRssiMin: -95, bleDedupMs: 1000, bleRateMax: 50, bleAllow: "", bleDeny: "", bleBatchMs: 100 };
  const devices = ENV.XZG_BLE_EMPTY ? [] : [...DEVICES(), ...(ENV.XZG_BLE_ALL ? allDevices() : [])], near = NEARBY(), clients = new Set();
  let until = 0;
  const running = () => cfg.bleRole === 2 && !ERR, left = () => Math.max(0, Math.round((until - Date.now()) / 1000));
  const status = () => ({ running: running(), scanning: running(), rate: running() ? 9 + Math.floor(Math.random() * 6) : 0, devices: devices.length, online: devices.filter((d) => d.online).length, max: MAX, nearby: running() ? left() : 0, err: ["noMem", "scan", "noStorage"].includes(ERR) ? ERR : null });
  const out = (d) => ({ mac: d.mac, id: d.mac.replace(/:/g, "").toLowerCase(), ...Object.fromEntries(Object.entries(d).filter(([k]) => !["mac", "secret"].includes(k))) });
  const sse = (e, o) => clients.forEach((c) => c.write(`event: ${e}\ndata: ${JSON.stringify(o)}\n\n`));
  const proxy = () => ({ advRate: 42 + Math.floor(Math.random() * 10), advDropped: 3, clients: 1, connUsed: 1, connMax: 3, heapMin: 61440,
    devices: [{ mac: "A4:C1:38:12:34:56", name: "LYWSD03MMC", rssi: -61, age: 1 }, { mac: "58:2D:34:AB:CD:EF", name: "", rssi: -78, age: 4 }, { mac: "E7:2E:00:11:22:33", name: "Mi Band", rssi: -90, age: 9 }] });
  // life: temperatures move, the remote is pressed every 6 s (shown for one second, as in the firmware)
  let n = 0;
  setInterval(() => {
    if (!running() || !clients.size) return;
    n++;
    devices.forEach((d) => d.age !== null && d.online && (d.age = n % 7 ? d.age + 1 : 0));
    const t = devices.find((d) => d.enabled && d.fmt === "pvvx"), r = devices.find((d) => d.enabled && d.vals.some((x) => x.k === "event"));
    if (t && n % 3 === 0) { t.vals[0].v = Math.round((21 + Math.random()) * 100) / 100; t.age = 0; sse("ble_dev", out(t)); }
    if (r && n % 6 < 2) { r.vals.find((x) => x.k === "event").v = n % 6 ? null : EVENTS[(n / 6) % EVENTS.length]; r.age = 0; sse("ble_dev", out(r)); }
    if (n % 5 === 0) sse("ble_status", status());
  }, 1000).unref();

  const badBody = (b) => b !== null && !(b.height >= 100 && b.height <= 220 && b.born >= 1900 && ["m", "f"].includes(b.sex));
  function command(cmd, b) {
    const fail = (reason) => ({ event: "error", cmd, reason });
    if (ERR === "restart" || cfg.bleRole !== 2) return fail("notRunning");
    if (!["add", "set", "delete"].includes(cmd)) return fail("unknownCmd");
    if (!b || typeof b !== "object") return fail("badJson");
    if (!/^([0-9A-F]{2}:){5}[0-9A-F]{2}$/i.test(b.mac || "")) return fail("badMac");
    const mac = b.mac.toUpperCase(), d = devices.find((x) => x.mac === mac), i = near.findIndex((x) => x.mac === mac);
    if (cmd === "add" ? d : !d) return fail(d ? "exists" : "notFound");
    if (b.name !== undefined && (!b.name || Buffer.byteLength(b.name) > 63)) return fail("badName");
    if (b.key && !/^([0-9a-f]{24}|[0-9a-f]{32})$/i.test(b.key)) return fail("badKey");
    if (b.body !== undefined && badBody(b.body)) return fail("badBody");
    if (cmd === "add" && devices.length >= MAX) return fail("full");
    if (ERR === "noStorage") return fail("noStorage");
    if (cmd === "delete") { devices.splice(devices.indexOf(d), 1); sse("ble_dev", { mac, gone: true }); sse("ble_status", status()); return { ok: true }; }
    const t = d || (i >= 0 ? near.splice(i, 1)[0] : dev(0, "", "generic", "", [bin("presence", null)], { mac, online: false, rssi: null, age: null }));
    if (b.name) t.name = b.name;
    if (!t.name) t.name = t.model || mac.replace(/:/g, "").toLowerCase();
    if (b.enabled !== undefined) t.enabled = t.online = b.enabled;
    if (b.key !== undefined) { // a key of zeros is a wrong one
      t.key = !!b.key;
      if (t.enc !== "none") t.enc = !b.key ? "need" : /^0+$/.test(b.key) ? "bad" : "ok";
      if (t.enc === "ok" && !t.vals.length) t.vals = [bin("motion", true), num("illuminance", 55, "lx"), num("battery", 78, "%")];
    }
    if (b.body !== undefined) b.body ? (t.body = b.body) : delete t.body;
    if (!d) devices.push(t);
    sse("ble_dev", out(t)); sse("ble_status", status());
    return out(t);
  }
  const read = (req, done) => { let s = ""; req.on("data", (x) => (s += x)).on("end", () => done(s)); };
  return {
    cfg,
    root: () => ({ bleOn: cfg.bleRole ? 1 : 0, bleRole: cfg.bleRole, ...(cfg.bleRole === 1 && { bleCln: 1 }), ...(cfg.bleRole === 2 && { bleDev: status().online }) }),
    attachSse(res) { clients.add(res); res.on("close", () => clients.delete(res)); if (cfg.bleRole === 2) res.write(`event: ble_status\ndata: ${JSON.stringify(status())}\n\n`); },
    handle(req, res, u) {
      const json = (o) => { res.writeHead(o.event === "error" ? CODES[o.reason] || 400 : 200, { "Content-Type": "application/json", "Cache-Control": "no-store" }); res.end(JSON.stringify(o)); return true; };
      const q = u.searchParams;
      if (u.pathname === "/api" && req.method === "GET" && q.get("action") === "0" && q.get("page") === "12") return json(cfg);
      if (u.pathname === "/api" && req.method === "GET" && q.get("action") === "1" && q.get("param") === "ble") return json(proxy());
      if (u.pathname === "/saveParams" && req.method === "POST" && (/\/ble$/.test(req.headers.referer || "") || /(^|&)pageId=12(&|$)/.test(req.rawBody || ""))) { // the /ble page or Settings > Modules
        read(req, (s) => { for (const [k, x] of new URLSearchParams(s)) if (k in cfg) cfg[k] = typeof cfg[k] === "number" ? +x : x; res.writeHead(200, { "Content-Type": "text/plain" }); res.end("ok"); });
        return true;
      }
      if (!u.pathname.startsWith("/api/ble/")) return false;
      const name = u.pathname.slice(9);
      if (req.method === "GET") {
        if (name === "status") return json(status());
        if (ERR === "restart" || cfg.bleRole !== 2) return json({ event: "error", cmd: name, reason: "notRunning" });
        if (name === "devices") return json({ devices: devices.map(out) });
        if (name !== "nearby") return json({ event: "error", cmd: name, reason: "unknownCmd" });
        if (!until) setTimeout(() => near.push(dev(38, "Late sensor", "std", "", [num("temperature", 20.5, "°C")])), 5000).unref();
        until = Date.now() + 120000;
        near.forEach((d) => { d.rssi = Math.min(-40, d.rssi + Math.round(Math.random() * 4 - 2)); });
        return json({ left: 120, devices: running() ? near.map((d) => ({ mac: d.mac, name: d.name, fmt: d.fmt, model: d.model, enc: d.enc, rssi: d.rssi, age: d.age, vals: d.vals })) : [] });
      }
      read(req, (s) => { let b; try { b = JSON.parse(s); } catch { b = null; } json(command(name, b)); });
      return true;
    },
  };
}
