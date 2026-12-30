// Radio tools without hardware: /api/radioops/* + SSE event "radioops" (contract: radio-scan PLAN2 §8).
// uart 0 = Silabs EZSP bridge (NVM3 override + write-once MFG available), uart 1 = TI Z-Stack local coordinator (NV override).
// Env XZG_RADIOOPS_BUSY=client -> caps busy + POST 409.
export function createRadioOpsMock() {
  const clients = new Set();
  let id = 0, tmr = null, bk = null, st = { id: 0, uart: 0, op: "none", state: "idle", progress: 0, step: "", error: null, restart: false };
  const chip = [
    { proto: "ezsp", mode: "bridge", active: "0c4314fffe12ab01", source: "factory", nv: null, mfg: null, canNv: true, canMfg: true, mfgUsed: false },
    { proto: "zstack", mode: "local", active: "00124b0029aa5501", source: "factory", nv: null, canNv: true, canMfg: false, mfgUsed: false },
  ];
  const ev = (o) => { const d = `event: radioops\ndata: ${JSON.stringify(o)}\n\n`; clients.forEach((c) => c.write(d)); };
  const json = (res, code, o) => { res.writeHead(code, { "Content-Type": "application/json", "Cache-Control": "no-store" }); res.end(JSON.stringify(o)); };
  const caps = (u) => {
    const busy = process.env.XZG_RADIOOPS_BUSY || (st.state === "running" ? "op" : null);
    return { uart: u, proto: chip[u].proto, mode: chip[u].mode, supported: true, erase: ["full", "quick"], ieee: { read: true, ccfg: false }, backup: true, restore: true, busy: !!busy, busyReason: busy };
  };
  function run(u, op, steps, after) {
    st = { id: ++id, uart: u, op, state: "running", progress: 0, step: steps[0], error: null, restart: false };
    let k = 0;
    clearInterval(tmr);
    tmr = setInterval(() => {
      st.progress = Math.min(100, (k += 10));
      st.step = steps[Math.min(steps.length - 1, Math.floor((k / 100) * steps.length))];
      ev({ id: st.id, op, t: "progress", progress: st.progress, step: st.step, error: "" });
      if (k >= 100) { clearInterval(tmr); after(); st.state = "done"; ev({ id: st.id, op, t: "done", progress: 100, step: st.step, error: "" }); }
    }, 300);
  }
  return {
    attachSse(res) { clients.add(res); res.on("close", () => clients.delete(res)); },
    handle(req, res, u) {
      const p = u.pathname;
      if (!p.startsWith("/api/radioops/")) return false;
      const cmd = p.slice(14), q = +u.searchParams.get("uart") === 1 ? 1 : 0;
      if (cmd === "caps" && req.method === "GET") return json(res, 200, caps(q)), true;
      if (cmd === "status" && req.method === "GET") return json(res, 200, st), true;
      if (cmd === "backup" && req.method === "GET") {
        const c = caps(q);
        if (c.busy) return json(res, 409, { ok: false, error: "busy", reason: c.busyReason });
        run(q, "backup", ["nib", "keys", "devices"], () => { bk = { id: st.id, uart: q }; });
        return json(res, 200, { ok: true, id: st.id }), true;
      }
      if (cmd === "backup/file" && req.method === "GET") {
        if (!bk || +u.searchParams.get("id") !== bk.id) return json(res, 404, { ok: false, error: "expired" }), true;
        const f = { metadata: { format: "zigpy/open-coordinator-backup", version: 1, source: "XZG mock", internal: { xzg: { chip: chip[bk.uart].proto === "ezsp" ? "silabs" : "ti" } } },
          coordinator_ieee: chip[bk.uart].active, pan_id: "1a62", extended_pan_id: "dddddddddddddddd", nwk_update_id: 0, security_level: 5, channel: 11, channel_mask: [11],
          network_key: { key: "01030507090b0d0f00020406080a0c0d", sequence_number: 0, frame_counter: 12345 }, devices: [] };
        res.writeHead(200, { "Content-Type": "application/json", "Cache-Control": "no-store", "Content-Disposition": `attachment; filename="xzg-backup-uart${bk.uart + 1}.json"` });
        bk = null;
        return res.end(JSON.stringify(f, null, 2)), true;
      }
      if (cmd === "ieee" && req.method === "GET") {
        const c = chip[q], o = { uart: q, proto: c.proto, active: c.active, source: c.source, canNv: c.canNv, canMfg: c.canMfg, mfgUsed: c.mfgUsed, canCcfg: false };
        if (c.nv) o.nv = c.nv;
        if (c.mfg) o.mfg = c.mfg;
        return json(res, 200, o), true;
      }
      if (req.method !== "POST") return json(res, 405, { ok: false, error: "method" }), true;
      const body = [];
      req.on("data", (c) => body.push(c));
      req.on("end", () => {
        let b = {};
        try { b = JSON.parse(Buffer.concat(body).toString() || "{}"); } catch { return json(res, 400, { ok: false, error: "bad_param", field: "body" }); }
        const n = cmd === "restore" ? q : b.uart ?? 0;
        if (n !== 0 && n !== 1) return json(res, 400, { ok: false, error: "bad_param", field: "uart" });
        const c = caps(n), ch = chip[n];
        if (c.busy) return json(res, 409, { ok: false, error: "busy", reason: c.busyReason });
        if (cmd === "restore") {
          if (u.searchParams.get("confirm") !== "RESTORE") return json(res, 428, { ok: false, error: "confirm_required" });
          if (!b.metadata || b.metadata.format !== "zigpy/open-coordinator-backup") return json(res, 400, { ok: false, error: "bad_param", field: "body" });
          const fam = (b.metadata.internal && b.metadata.internal.xzg && b.metadata.internal.xzg.chip) || null;
          const mism = fam && fam !== (ch.proto === "ezsp" ? "silabs" : "ti");
          run(n, "restore", ["parse", "erasing", "writing", "verifying"], () => { st.restart = ch.mode === "local"; });
          if (mism) { clearInterval(tmr); st.state = "error"; st.error = "mismatch"; ev({ id: st.id, op: "restore", t: "error", progress: 0, step: "parse", error: "mismatch" }); }
          return json(res, 200, { ok: true, id: st.id });
        }
        if (cmd === "erase") {
          if (b.level && b.level !== "full" && b.level !== "quick") return json(res, 400, { ok: false, error: "bad_param", field: "level" });
          if (b.confirm !== "ERASE") return json(res, 428, { ok: false, error: "confirm_required" });
          run(n, "erase", ["reading", "erasing", "erasing", "verifying"], () => { st.restart = ch.mode === "local"; });
          return json(res, 200, { ok: true, id: st.id });
        }
        if (cmd !== "ieee") return json(res, 404, { ok: false, error: "unknown" });
        const m = b.method;
        if (!["nv", "mfg", "ccfg", "clear"].includes(m)) return json(res, 400, { ok: false, error: "bad_param", field: "method" });
        if (m !== "clear" && !/^[0-9a-f]{16}$/.test(b.ieee || "")) return json(res, 400, { ok: false, error: "bad_param", field: "ieee" });
        if (b.confirm !== "IEEE") return json(res, 428, { ok: false, error: "confirm_required" });
        if ((m === "mfg" || m === "ccfg") && (b.again !== b.ieee || b.confirm2 !== (m === "mfg" ? "PERMANENT" : "CCFG"))) return json(res, 428, { ok: false, error: "confirm_required" });
        if (m === "ccfg" || (m === "mfg" && !ch.canMfg)) return json(res, 501, { ok: false, error: "unsupported", reason: m });
        run(n, "ieee", ["writing", "verifying"], () => {
          if (m === "clear") (ch.nv = null), (ch.active = n ? "00124b0029aa5501" : "0c4314fffe12ab01"), (ch.source = "factory");
          else if (m === "nv") (ch.nv = b.ieee), (ch.active = b.ieee), (ch.source = "nv");
          else (ch.mfg = b.ieee), (ch.mfgUsed = true), (ch.canMfg = false), (ch.active = ch.nv || b.ieee), (ch.source = ch.nv ? "nv" : "mfg");
        });
        json(res, 200, { ok: true, id: st.id });
      });
      return true;
    },
  };
}
