// Radio channel energy scan without hardware: /api/radioscan/* + SSE event "radioscan" (contract: radio-scan PLAN §4).
// uart 0 = EZSP bridge (dBm), uart 1 = Z-Stack local coordinator (unit relative, needsConfirm). A pass takes ~16 x 250 ms.
// Env XZG_RADIOSCAN_BUSY=client -> caps busy + start 409; XZG_RADIOSCAN_UNSUP=zstack_no_network -> uart 1 unsupported.
const ALL = 0x07fff800;
const BASE = [-92, -90, -85, -70, -95, -88, -60, -58, -66, -91, -94, -89, -80, -93, -96, -97]; // ch 11..26
export function createRadioScanMock() {
  const clients = new Set();
  let id = 0, tmr = null, st = { id: 0, state: "idle", uart: 0, proto: "ezsp", unit: "dbm", pass: 0, repeat: 1, progress: 0, channels: chans(), currentChannel: 15, error: null, ts: 0 };
  function chans() { return Array.from({ length: 16 }, (_, i) => ({ ch: 11 + i, dbm: null, peak: null, raw: null })); }
  const ev = (o) => { const d = `event: radioscan\ndata: ${JSON.stringify(o)}\n\n`; clients.forEach((c) => c.write(d)); };
  const json = (res, code, o) => { res.writeHead(code, { "Content-Type": "application/json", "Cache-Control": "no-store" }); res.end(JSON.stringify(o)); };
  const caps = (uart) => {
    const busy = process.env.XZG_RADIOSCAN_BUSY || (st.state === "running" ? "scan" : null);
    const zs = uart === 1, unsup = zs ? process.env.XZG_RADIOSCAN_UNSUP || null : null;
    return { uart, proto: zs ? "zstack" : "ezsp", mode: zs ? "local" : "bridge", supported: !unsup, reason: unsup, needsConfirm: zs,
      duration: zs ? { min: 0, max: 5, default: 3 } : { min: 0, max: 6, default: 3 }, busy: !!busy, busyReason: busy, currentChannel: zs ? 15 : null };
  };
  function run(uart, mask, repeat) {
    const c = caps(uart), list = [];
    for (let ch = 11; ch <= 26; ch++) if (mask & (1 << ch)) list.push(ch);
    st = { id: ++id, state: "running", uart, proto: c.proto, unit: c.proto === "zstack" ? "relative" : "dbm", pass: 1, repeat, progress: 0, channels: chans(), currentChannel: c.currentChannel, error: null, ts: Math.floor(Date.now() / 1000) };
    let k = 0;
    const total = list.length * repeat;
    clearInterval(tmr);
    tmr = setInterval(() => {
      const ch = list[k % list.length], e = st.channels[ch - 11];
      const dbm = Math.max(-100, Math.min(-20, BASE[ch - 11] + Math.round(Math.random() * 10 - 5)));
      e.dbm = dbm; e.peak = e.peak == null ? dbm : Math.max(e.peak, dbm);
      if (st.unit === "relative") e.raw = Math.round(((dbm + 100) * 255) / 80);
      st.pass = Math.floor(k / list.length) + 1;
      ev({ id: st.id, t: "ch", ch, dbm, peak: e.peak, pass: st.pass });
      st.progress = Math.round((++k * 100) / total);
      ev({ id: st.id, t: "progress", progress: st.progress });
      if (k >= total) { clearInterval(tmr); st.state = "done"; ev({ id: st.id, t: "done" }); }
    }, 250);
  }
  return {
    attachSse(res) { clients.add(res); res.on("close", () => clients.delete(res)); },
    handle(req, res, u) {
      const p = u.pathname;
      if (!p.startsWith("/api/radioscan/")) return false;
      const cmd = p.slice(15);
      if (cmd === "caps" && req.method === "GET") return json(res, 200, caps(+u.searchParams.get("uart") === 1 ? 1 : 0)), true;
      if (cmd === "status" && req.method === "GET") return json(res, 200, st), true;
      if (req.method !== "POST") return json(res, 405, { ok: false, error: "method" }), true;
      const body = [];
      req.on("data", (c) => body.push(c));
      req.on("end", () => {
        if (cmd === "abort") {
          if (st.state === "running") { clearInterval(tmr); st.state = "aborted"; ev({ id: st.id, t: "aborted" }); }
          return json(res, 200, { ok: true });
        }
        if (cmd !== "start") return json(res, 404, { ok: false, error: "unknown" });
        let b = {};
        try { b = body.length ? JSON.parse(Buffer.concat(body).toString()) : {}; } catch { return json(res, 400, { ok: false, error: "bad_param", field: "body" }); }
        const uart = b.uart ?? 0, c = caps(uart === 1 ? 1 : 0), mask = b.mask ?? ALL, dur = b.duration ?? c.duration.default, rep = b.repeat ?? 1;
        if (uart !== 0 && uart !== 1) return json(res, 400, { ok: false, error: "bad_param", field: "uart" });
        if (!Number.isInteger(mask) || !(mask & ALL) || mask & ~ALL) return json(res, 400, { ok: false, error: "bad_param", field: "mask" });
        if (!Number.isInteger(dur) || dur < c.duration.min || dur > c.duration.max) return json(res, 400, { ok: false, error: "bad_param", field: "duration" });
        if (!Number.isInteger(rep) || rep < 1 || rep > 10) return json(res, 400, { ok: false, error: "bad_param", field: "repeat" });
        if (!c.supported) return json(res, 501, { ok: false, error: "unsupported", reason: c.reason });
        if (c.busy) return json(res, 409, { ok: false, error: "busy", reason: c.busyReason });
        if (c.needsConfirm && b.confirm !== true) return json(res, 428, { ok: false, error: "confirm_required" });
        run(c.uart, mask, rep);
        json(res, 200, { ok: true, id: st.id });
      });
      return true;
    },
  };
}
