// Stateful stand-in for the local Zigbee coordinator: /api/zigbee/* and the zb_* SSE events of /events.
// Shapes follow https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/ZIGBEE_INTERFACES.md §4 (status, DEV, EXP, events) and §6 (ZCFG). Loaded by tools/web/devserver.mjs:
//   node tools/web/devserver.mjs mock-zigbee 3000   ->   http://localhost:3000/zigbee
// (or any device, then switch with ?dev=mock-zigbee). Seed data: zigbee.json next to this file.
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const BASE = "/api/zigbee/";
const IEEE = /^[0-9a-f]{16}$/;
const INTERVIEW = ["new", "nodeDesc", "activeEp", "simpleDesc", "basic", "library", "bindReport", "done"];
const LIMITS = { // ZCFG ranges of §6 / §10
  zbPort: [0, 3], zbAdapter: [0, 4], zbBaud: [9600, 4000000], zbChannel: [0, 26],
  zbMaxDev: [1, 400],
};
const RESTART_KEYS = ["zbPort", "zbAdapter", "zbUrl", "zbBaud", "zbChannel"];
const clone = (o) => JSON.parse(JSON.stringify(o));
const now = () => Math.floor(Date.now() / 1000);

export function createZigbeeMock(seedFile = path.join(here, "zigbee.json")) {
  const seed = JSON.parse(fs.readFileSync(seedFile, "utf8"));
  const newest = Math.max(...seed.devices.map((d) => d.lastSeen));
  const s = {
    settings: { ...seed.settings },
    cntAt: now() - 3600,
    status: { ...seed.status, permitJoin: 0 },
    devices: clone(seed.devices).map((d) => ({ ...d, lastSeen: now() - (newest - d.lastSeen) })), // seed times are relative to the newest one
    joining: clone(seed.joining),
    groups: clone(seed.groups || []), // seed groups; membership is in devices[].groups
    permit: 0,
    joinAt: 0,
    diag: {},
    mapTs: 0,
    baseUptime: seed.status.uptime || 0,
    t0: Date.now(),
    tick: 0,
    sse: new Set(),
  };
  const emit = (event, obj) => {
    const line = `event: ${event}\ndata: ${JSON.stringify(obj)}\n\n`;
    for (const res of s.sse) res.write(line);
  };
  const find = (ieee) => s.devices.find((d) => d.ieee === ieee);
  // stage 4: neighbor tables + per-device binds/reporting (shapes of /api/zigbee/map and /diag)
  const mapJson = () => {
    const nodes = [{ ieee: s.status.ieee, nwk: "0000", type: "coordinator", name: "Coordinator" },
      ...s.devices.map((d) => ({ ieee: d.ieee, nwk: d.nwk, type: d.type, name: d.name, online: d.active !== false }))];
    const routers = s.devices.filter((d) => d.type === "router");
    const links = [];
    s.devices.forEach((d, i) => {
      const parent = d.type === "router" || !routers.length ? "0000" : routers[i % routers.length].nwk;
      links.push({ from: parent, to: d.nwk, toIeee: d.ieee, lqi: d.lqi || 100, rel: "child", kind: "lqi" });
    });
    routers.forEach((a, i) => routers.slice(i + 1).forEach((b) => links.push({ from: a.nwk, to: b.nwk, lqi: 120, rel: "sibling", kind: "lqi" })));
    return { ts: s.mapTs || now(), busy: false, nodes, links };
  };
  const diagSeed = (d) => {
    const in1 = (d.ep[0] && d.ep[0].in) || [];
    const cls = in1.filter((c) => [6, 8, 0x402, 0x405, 0x702, 0xb04, 1].includes(c));
    return { binds: cls.map((c) => ({ ep: d.ep[0].ep, cluster: c, dst: s.status.ieee, dstEp: 1 })),
      reporting: cls.map((c) => ({ ep: d.ep[0].ep, cluster: c, attr: c === 1 ? 0x21 : 0, status: 0, type: c === 6 ? 0x10 : 0x21, min: c === 6 ? 0 : 10, max: 600, change: c === 6 ? 0 : 1, src: "device" })),
      attrs: (d.ep[0] ? [[0, 4, "ok", 0x42, "SONOFF"], [0, 5, "ok", 0x42, "S60ZBTPF"], [0, 0x4000, "unsupported"], [6, 0, "ok", 0x10, 1], [6, 0x4003, "ok", 0x30, 2],
        [6, 0x8002, "unsupported"], [0xb04, 0x505, "ok", 0x21, 231], [0xb04, 0x508, "ok", 0x21, 120], [0xb04, 0x50b, "ok", 0x29, 25], [0xb04, 0x600, "unsupported"],
        [0xb04, 0x601, "timeout"], [0x702, 0, "ok", 0x25, 1234], [0x702, 0x301, "error"], [0x702, 0x302, "notRead"]].filter((a) => in1.includes(a[0])).map(([c, a, st, type, value]) =>
        ({ ep: d.ep[0].ep, cluster: c, attr: a, st, ...(st === "ok" ? { type, value } : {}), ...(st === "unsupported" ? { status: 0x86 } : st === "error" ? { status: 0x87 } : {}), ts: now() })) : []),
      neighbors: [], ts: { binds: now(), reporting: now() }, libBinds: [], libReporting: [], busy: false };
  };
  const dev = (d) => { const { ep, exposes, state, options, warnings, desc, descOptions, mute, ...rest } = d; return rest; };
  const count = () => s.devices.filter((d) => d.type !== "coord").length;

  // network life: permit-join countdown, uptime, link quality, sensor values, interviews, a device joining
  setInterval(() => {
    s.tick++;
    s.status.uptime = s.baseUptime + Math.floor((Date.now() - s.t0) / 1000);
    if (s.permit > 0) {
      s.permit--;
      s.status.permitJoin = s.permit;
      emit("zb_permit", { permitJoin: s.permit });
    }
    if (s.joinAt && Date.now() >= s.joinAt) {
      s.joinAt = 0;
      if (s.permit <= 0) return; // window closed before the device showed up
      if (count() >= s.settings.zbMaxDev) return emit("zb_event", { event: "limitReached", ieee: s.joining.ieee });
      s.devices.push({ ...clone(s.joining), joined: now(), lastSeen: now(), interview: "new", lib: "pending", active: true, ivStep: 0, ivAt: s.tick + 2 });
      emit("zb_event", { event: "joined", ieee: s.joining.ieee });
      emit("zb_device", dev(s.devices[s.devices.length - 1]));
    }
    let iv = false;
    for (const d of s.devices) {
      if (!d.ivAt || s.tick < d.ivAt) continue;
      d.ivStep = (d.ivStep ?? 0) + 1;
      d.interview = INTERVIEW[Math.min(d.ivStep, INTERVIEW.length - 1)];
      if (d.ivStep >= 5) d.lib = d.ieee === s.joining.ieee ? "ok" : "ok";
      d.ivAt = d.interview === "done" ? 0 : s.tick + 2;
      iv = true;
      if (d.interview === "done") { d.lastSeen = now(); emit("zb_event", { event: "interviewFinished", ieee: d.ieee }); }
      emit("zb_device", dev(d));
    }
    s.status.devices = count();
    if (iv) emit("zb_status", s.status);
  }, 1000).unref();

  setInterval(() => {
    const live = s.devices.filter((d) => d.active && d.interview === "done");
    if (!live.length || !s.sse.size) return;
    const d = live[Math.floor(Math.random() * live.length)];
    const mains = d.power === "mains";
    d.lqi = Math.max(20, Math.min(254, d.lqi + Math.round((Math.random() - 0.5) * 6)));
    if (d.state.linkQuality !== undefined) d.state.linkQuality = d.lqi;
    const st = { linkQuality: d.lqi };
    const round = (v) => Math.round(v * 10) / 10;
    if (mains) d.lastSeen = now();
    if ("temperature" in d.state) st.temperature = round(d.state.temperature = Math.max(-40, Math.min(60, d.state.temperature + (Math.random() - 0.5) * 0.3)));
    if ("humidity" in d.state) st.humidity = Math.round((d.state.humidity = Math.max(0, Math.min(100, d.state.humidity + (Math.random() - 0.5) * 2))));
    if ("power" in d.state) st.power = round(d.state.power = Math.max(0, d.state.status === "on" ? d.state.power + (Math.random() - 0.5) * 4 : 0));
    if (mains && s.tick % 4 === 0) { // battery devices report rarely: their lastSeen moves only sometimes
      d.lastSeen = now();
    }
    const ep = d.ep[0]?.ep ?? 1;
    emit("zb_state", { ieee: d.ieee, ep, values: st });
    if (s.tick % 3 === 0) emit("zb_device", dev(d));
  }, 3000).unref();

  // the settings rules of main/zigbee_api.c cfg_patch()
  const applySettings = (b) => {
    const old = { ...s.settings }, next = { ...s.settings };
    for (const [k, v] of Object.entries(b)) {
      if (!(k in LIMITS)) continue; // unknown keys are ignored
      if (typeof v !== "number") return { error: "badRequest" };
      if (v < LIMITS[k][0] || v > LIMITS[k][1]) return { error: "badRequest" };
      next[k] = v;
    }
    if (b.zbTxPower !== undefined) { // "default" or signed dBm (a string from the form); the mock radio clamps to -20..+20 like a PA build
      const t = String(b.zbTxPower);
      if (t !== "default" && !/^-?\d+$/.test(t)) return { error: "badRequest" };
      if (t !== "default" && (+t < -30 || +t > 30)) return { error: "badRequest" };
      next.zbTxPower = t;
      delete s.status.txPowerError;
      if (t === "default") { s.status.txPowerSet = "default"; if (s.status.txPower !== null && old.zbTxPower !== "default") s.status.txPowerError = "resetNeeded"; }
      else if (+t > 20) { s.status.txPowerSet = +t; s.status.txPowerError = "refused"; }
      else { s.status.txPowerSet = +t; s.status.txPower = +t; }
    }
    if (typeof b.zbUrl === "string" && b.zbUrl.length >= 64) return { error: "badRequest" };
    if (b.zbUrl !== undefined && typeof b.zbUrl !== "string") return { error: "badRequest" };
    if (b.zbUrl !== undefined) next.zbUrl = b.zbUrl;
    if (next.zbChannel > 0 && next.zbChannel < 11) return { error: "badRequest" };
    if (next.zbPort === 3 && !/^tcp:\/\/\S/.test(next.zbUrl)) return { error: "badRequest" };
    if ((next.zbPort === 1 || next.zbPort === 2) && next["zbAdp" + next.zbPort] < 0) return { error: "uartBusy" }; // raw role
    if (next.zbPort !== 3) next.zbUrl = "";
    if (next.zbPort === 1 || next.zbPort === 2) uMode[next.zbPort] = 2; // that UART: local; the other one keeps USB / network
    const restart = RESTART_KEYS.some((k) => old[k] !== next[k]) && (old.zbPort > 0 || next.zbPort > 0);
    s.settings = next;
    s.status.mode = next.zbPort > 0 ? 1 : 0;
    s.status.state = next.zbPort > 0 ? "up" : "down";
    s.status.maxDevices = next.zbMaxDev;
    emit("zb_status", s.status);
    return { restart };
  };

  // UART side of the line (hw config): the zbPort save switches a UART to local (2) and the previous local one back to
  // network (0), as zigbee_api.c does; the role of a UART is its radio type (zbAdpN = role - 1, -1 = raw)
  const uMode = { 1: 0, 2: 1 }; // UART 2 starts as a USB bridge: the Modules hint about it
  const uartApi = (req, res, u) => {
    if (u.pathname !== "/api" || req.method !== "GET") return false;
    const q = u.searchParams, a = q.get("action"), json = (o) => { res.writeHead(200, { "Content-Type": "application/json", "Cache-Control": "no-store" }); res.end(JSON.stringify(o)); };
    const mode = (n) => (s.settings.zbPort === n ? 2 : uMode[n] === 2 ? 0 : uMode[n]);
    const role = (n) => (s.settings["zbAdp" + n] >= 0 ? s.settings["zbAdp" + n] + 1 : 0);
    if (a === "0" && q.get("page") === "3")
      return json({ uart1TcpPort: 6638, uart2TcpPort: 6639, uart1On: true, uart2On: true, uart1Role: role(1), uart2Role: role(2), uart1Baud: 115200, uart2Baud: 115200, uart1Mode: mode(1), uart2Mode: mode(2), zbAvail: 1 });
    if (a === "0" && q.get("page") === "9") return json({ "1uartRx": 16, "1uartTx": 17, "2uartRx": 4, "2uartTx": 5, "1uartRole": role(1), "2uartRole": role(2) });
    if (a === "8" && q.get("cmd") === "19") {
      const n = +q.get("uart") === 2 ? 2 : 1, r = +q.get("role");
      if (!(r >= 0 && r <= 3) || (r === 0 && s.settings.zbPort === n)) { res.writeHead(400); res.end("Bad role"); return true; }
      s.settings["zbAdp" + n] = r - 1;
      res.writeHead(200, { "Content-Type": "text/plain" }); res.end("ok"); return true;
    }
    return false;
  };

  const handle = (req, res, u) => {
    if (uartApi(req, res, u)) return true; // #363: the UARTs page data, UART pins, CMD_UART_ROLE for the Modules card
    if (!u.pathname.startsWith(BASE) && u.pathname !== "/saveParams") return false;
    const send = (code, obj) => {
      res.writeHead(code, { "Content-Type": "application/json", "Cache-Control": "no-store" });
      res.end(JSON.stringify(obj));
    };
    const fail = (code, error) => send(code, { error });
    const ok = () => send(200, { ok: true });
    const ep = u.pathname.slice(BASE.length);
    const on = () => s.settings.zbPort > 0;
    const body = () =>
      new Promise((resolve) => {
        const ch = [];
        req.on("data", (c) => ch.push(c));
        req.on("end", () => {
          try {
            resolve(JSON.parse(Buffer.concat(ch).toString("utf8") || "null"));
          } catch {
            resolve(undefined);
          }
        });
        req.on("error", () => resolve(undefined));
      });
    const validIeee = (v) => typeof v === "string" && IEEE.test(v);

    const run = async () => {
      if (u.pathname === "/saveParams") {
        // the common settings save (functions.js form.saveParams): urlencoded, pageId 13 = Zigbee; other pages just "ok"
        const raw = await new Promise((r) => { const ch = []; req.on("data", (c) => ch.push(c)); req.on("end", () => r(Buffer.concat(ch).toString("utf8"))); });
        const f = Object.fromEntries(new URLSearchParams(raw));
        const txt = (code, t) => { res.writeHead(code, { "Content-Type": "text/plain" }); res.end(t); };
        if (f.pageId !== "13") return txt(200, "ok");
        const b = {};
        for (const k of Object.keys(s.settings)) if (k in f) b[k] = typeof s.settings[k] === "number" ? Number(f[k]) || 0 : f[k];
        const r = applySettings(b);
        return r.error ? txt(400, r.error) : txt(200, r.restart ? "restart" : "ok");
      }
      if (ep === "settings") {
        if (req.method === "GET") return send(200, { ...s.settings, restart: false });
        return fail(404, "notFound");
      }
      if (!on()) return fail(409, "disabled");
      if (ep === "status" && req.method === "GET") {
        s.status.devices = count();
        s.status.permitJoin = s.permit;
        return send(200, s.status);
      }
      if (ep === "devices" && req.method === "GET") return send(200, { devices: s.devices.map(dev) });
      // component >= 0.3.0: GET lib without a query returns the cluster name catalog (subset here)
      if (ep === "lib" && req.method === "GET" && !u.search)
        return send(200, { clusters: { 0: "Basic", 1: "Power Configuration", 6: "On/Off", 8: "Level Control", 0x402: "Temperature", 0x405: "Humidity", 0xef00: "Tuya", 0xfcc0: "Lumi" } });
      if (ep === "counters" && req.method === "GET") {
        const t = now() - s.cntAt;
        return send(200, { txOk: 120 + t, txFail: 3, noAck: 2, ccaFail: 0, noRoute: 1, since: t });
      }
      if (ep === "counters" && req.method === "POST") {
        if (u.searchParams.get("reset") !== "1") return fail(400, "badParam");
        s.cntAt = now();
        return send(200, { ok: true });
      }
      if (ep === "map" && req.method === "GET") return send(200, mapJson());
      if (ep === "map" && req.method === "POST") { s.mapTs = now(); return ok(); }
      if (ep === "diag" && req.method === "GET") {
        const d = find(u.searchParams.get("ieee"));
        if (!d) return fail(404, "notFound");
        const g = (s.diag[d.ieee] ||= diagSeed(d));
        return send(200, g);
      }
      if (ep === "device" && req.method === "GET") {
        const d = find(u.searchParams.get("ieee"));
        return d ? send(200, d) : fail(404, "notFound");
      }
      // groups (https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/ZIGBEE_INTERFACES.md §9): the mock applies membership at once (no device answer)
      const grp = (g) => {
        const members = s.devices.flatMap((d) => (d.groups || []).filter((x) => x.id === g.id).map((x) => ({ ieee: d.ieee, ep: x.ep, name: d.name, online: true })));
        const lists = members.map((m) => find(m.ieee).exposes.filter((x) => x.ep === m.ep).map((x) => x.name));
        const names = lists.length ? lists.reduce((acc, l) => acc.filter((n) => l.includes(n))) : [];
        const exposes = [...new Set(names)].map((n) => ({ ...find(members[0].ieee).exposes.find((x) => x.name === n), ep: undefined }));
        return { id: g.id, gid: "group_" + g.id, name: g.name || "group_" + g.id, online: members.length > 0, lqi: 0, members, exposes, state: g.state };
      };
      s.groups ||= [];
      if (ep === "groups" && req.method === "GET") return send(200, { groups: s.groups.map(grp) });
      if (req.method !== "POST") return fail(404, "notFound");
      const b = await body();
      if (ep === "groups") {
        const g = s.groups.find((x) => x.id === b?.id);
        if (b?.action === "create") {
          if (!Number.isInteger(b.id) || b.id < 1 || b.id > 0xfff7 || g) return fail(400, "badRequest");
          s.groups.push({ id: b.id, name: b.name || "", state: {} });
          return ok();
        }
        if (!g) return fail(404, "notFound");
        if (b.action === "delete") {
          s.groups = s.groups.filter((x) => x !== g);
          s.devices.forEach((d) => (d.groups = (d.groups || []).filter((x) => x.id !== g.id)));
          return ok();
        }
        if (b.action === "member") {
          const d = find(b.ieee);
          if (!d) return fail(404, "notFound");
          d.groups = (d.groups || []).filter((x) => !(x.id === g.id && x.ep === b.ep));
          if (b.cmd === "add") d.groups.push({ id: g.id, ep: b.ep });
          return send(200, { ok: true, status: 0 });
        }
        if (b.action === "set" && b.values && typeof b.values === "object") {
          Object.assign(g.state, b.values);
          return ok();
        }
        return fail(400, "badRequest");
      }
      if (ep === "permit_join") {
        const time = b?.time ?? 0;
        if (typeof time !== "number" || time < 0 || time > 254) return fail(400, "badRequest");
        if (b?.ieee != null && !validIeee(b.ieee)) return fail(400, "badRequest");
        s.permit = time;
        s.status.permitJoin = time;
        s.joinAt = time > 0 && !find(s.joining.ieee) ? Date.now() + 6000 + Math.random() * 6000 : 0;
        emit("zb_permit", { permitJoin: time });
        return send(200, { ok: true, permitJoin: time });
      }
      if (!validIeee(b?.ieee)) return fail(400, "badRequest");
      const d = find(b.ieee);
      if (!d) return fail(404, "notFound");
      if (ep === "device/rename") {
        if (typeof b.name !== "string" || !b.name.trim() || b.name.length >= 48) return fail(400, "badRequest");
        d.name = b.name.trim();
        emit("zb_device", dev(d));
        return ok();
      }
      if (ep === "device/remove") {
        s.devices = s.devices.filter((x) => x !== d);
        emit("zb_event", { event: "left", ieee: d.ieee });
        emit("zb_status", { ...s.status, devices: count() });
        return ok();
      }
      if (ep === "device/reinterview") {
        d.interview = "new";
        d.lib = "pending";
        d.ivStep = 0;
        d.ivAt = s.tick + 2;
        emit("zb_device", dev(d));
        return ok();
      }
      if (ep === "device/diag") {
        const g = (s.diag[d.ieee] ||= diagSeed(d));
        if (b.op === "binds" || b.op === "reporting") g.ts[b.op] = now();
        else if (b.op === "bind") g.binds.push({ ep: b.ep, cluster: b.cluster, ...(b.group != null ? { group: b.group } : { dst: b.dst, dstEp: b.dstEp }) });
        else if (b.op === "unbind") g.binds = g.binds.filter((x) => !(x.ep === b.ep && x.cluster === b.cluster && (x.dst || "") === (b.dst || "")));
        else if (b.op === "report") {
          const r = g.reporting.find((x) => x.ep === b.ep && x.cluster === b.cluster && x.attr === b.attr);
          if (r) Object.assign(r, { min: b.min, max: b.max, change: b.change, status: 0 });
        } else return fail(400, "badRequest");
        return ok();
      }
      if (ep === "device/options") {
        for (const [k, v] of Object.entries(b.options || {})) v === null ? delete d.options[k] : (d.options[k] = v);
        return ok();
      }
      if (ep === "device/set") {
        if (!Number.isInteger(b.ep) || !d.ep.some((e) => e.ep === b.ep) || !b.values || typeof b.values !== "object") return fail(400, "badRequest");
        // state keys behind an expose: a light has status/level/..., the others use their own key; read-only values are refused
        const sub = { light: ["status", "level", "color", "colorTemperature"], switch: ["status"], lock: ["status"], cover: ["cover", "position"], thermostat: ["targetTemperature", "systemMode"] };
        const base = (k) => k.replace(/_\d+$/, "");
        const known = (k) => !d.exposes.length ? k in d.state : d.exposes.some((x) => (sub[base(x.name)] ? sub[base(x.name)].includes(base(k)) : (x.key || x.name) === k && !["sensor", "binary"].includes(x.type)));
        if (!Object.keys(b.values).every(known)) return fail(400, "badRequest");
        console.log("set", d.name, "ep", b.ep, JSON.stringify(b.values));
        if (d.mute) return ok(); // "mute": true in the seed = a device that never answers
        setTimeout(() => {
          const v = { ...b.values };
          if ("cover" in v) (v.position = v.cover === "open" ? 100 : v.cover === "close" ? 0 : d.state.position), (v.cover = v.position ? "open" : "closed");
          Object.assign(d.state, v);
          d.lastSeen = now();
          emit("zb_state", { ieee: d.ieee, ep: b.ep, values: v });
        }, 600);
        return ok();
      }
      return fail(404, "notFound");
    };
    run().catch(() => fail(500, "failed"));
    return true;
  };

  return {
    handle,
    root: () => ({ zbOn: s.settings.zbPort > 0 ? 1 : 0, zbLine: ["off", "uart1", "uart2", "tcp"][s.settings.zbPort] || "off" }), // #363: menu + Modules follow the saved line
    attachSse(res) {
      s.sse.add(res);
      res.on("close", () => s.sse.delete(res));
    },
  };
}
