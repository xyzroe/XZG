// Infrared without hardware: /api/ir/* and the SSE events ir_status, ir_event (contract: docs/IR_INTERFACES.md of xzg_ir_component).
// "learn" answers with a code after 2 s.
const NEC = [9000, -4500, 562, -1687, 562, -562, 562, -562, 562];
export function createIrMock() {
  const presets = [{ id: 1, name: "TV power", timings: NEC, modulation: 38000, times: 1 }, { id: 2, name: "Fan speed 2", timings: NEC.slice(0, 7), modulation: 36000, times: 3 }];
  const cfg = { irDuty: 33, irIdle: 10, irJoin: 100, irMute: 50, irRxHz: 38000, irRxPub: false };
  const st = { tx: true, rx: true, state: "idle", preset: "New preset", name: "", max: 24, bytes: 1024, maxBytes: 49152, storage: true, learned: false, last: 0, sent: 41, received: 12, errors: 0, err: "" };
  let next = 3, last = null, timer;
  const clients = new Set();
  const status = () => ({ ...st, count: presets.length, listen: cfg.irRxPub || st.state === "learning" });
  const sse = (ev, o) => clients.forEach((c) => c.write(`event: ${ev}\ndata: ${JSON.stringify(o)}\n\n`));
  const push = () => sse("ir_status", status());
  const find = (b) => presets.find((p) => p.id === (typeof b === "number" ? b : b && b.id));
  const CODES = { notFound: 404, noLast: 404, unknownCmd: 404, nameUsed: 409 };

  function command(cmd, b) {
    const fail = (reason) => { st.err = reason; st.errors++; st.state = "error"; return { event: "error", cmd, reason }; };
    const ok = (o) => { st.err = ""; if (st.state === "error") st.state = "idle"; return o; };
    const p = find(b);
    switch (cmd) {
      case "send": if (!Array.isArray(b?.timings) || !(b.timings[0] > 0)) return fail("badTimings"); st.sent++; return ok({ event: "sending" });
      case "run": if (!p) return fail("notFound"); st.sent++; return ok({ event: "sending", id: p.id });
      case "learn":
        clearTimeout(timer);
        if (b === false) { st.state = "idle"; return ok({ event: "learnStopped" }); }
        st.state = "learning"; st.learned = false;
        timer = setTimeout(() => { last = { timings: NEC.map((x) => x + 20), modulation: cfg.irRxHz }; Object.assign(st, { state: "learned", learned: true, last: NEC.length }); st.received++; sse("ir_event", { event: "learned", n: NEC.length }); push(); }, 2000);
        return ok({ event: "learning" });
      case "save": {
        if (b?.id && !p) return fail("notFound");
        if (b?.name && presets.some((x) => x.name === b.name && x !== p)) return fail("nameUsed");
        if (!p && !Array.isArray(b?.timings)) return fail("noLast");
        const t = p || { id: next++, times: 1, modulation: 38000 };
        Object.assign(t, b, { name: b.name || t.name || "IR " + t.id });
        if (!p) presets.push(t);
        return ok({ event: "saved", id: t.id, name: t.name });
      }
      case "delete": if (!p) return fail("notFound"); presets.splice(presets.indexOf(p), 1); return ok({ event: "deleted", id: p.id });
    }
    return fail("unknownCmd");
  }

  return {
    cfg,
    attachSse(res) { clients.add(res); res.on("close", () => clients.delete(res)); res.write(`event: ir_status\ndata: ${JSON.stringify(status())}\n\n`); },
    handle(req, res, u) {
      if (!u.pathname.startsWith("/api/ir/")) return false;
      const name = u.pathname.slice(8);
      const out = (o) => { res.writeHead(o.event === "error" ? CODES[o.reason] || 400 : 200, { "Content-Type": "application/json", "Cache-Control": "no-store" }); res.end(JSON.stringify(o)); };
      if (req.method === "GET") {
        const p = presets.find((x) => x.id === +u.searchParams.get("id"));
        if (name === "preset") out(u.searchParams.has("last") ? (last ? { event: "last", ...last } : { event: "error", cmd: "get", reason: "noLast" }) : p ? { event: "preset", ...p } : { event: "error", cmd: "get", reason: "notFound" });
        else out({ status: status(), settings: cfg, export: { presets }, presets: presets.map(({ timings, ...x }) => ({ ...x, n: timings.length })) }[name] || { event: "error", cmd: name, reason: "unknownCmd" });
        return true;
      }
      let body = "";
      req.on("data", (d) => (body += d)).on("end", () => {
        let b;
        try { b = JSON.parse(body); } catch { b = body; }
        const r = command(name, b);
        out(r); sse("ir_event", r); push();
      });
      return true;
    },
  };
}
