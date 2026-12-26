// Infrared without hardware: /api/ir/* and the SSE events ir_status, ir_event (contract: docs/IR_INTERFACES.md of xzg_ir_component).
// "learn" answers after 2 s, in turn: a known NEC key (matches the preset "TV power"), an unknown NEC key, a raw code.
// XZG_IR_PROTOCOLS=0 = firmware built without protocols.
const PROTOCOLS = process.env.XZG_IR_PROTOCOLS === "0" ? [] : ["NEC", "Samsung32", "Sony", "RC5"];
const DATA_PROTOCOLS = PROTOCOLS.length ? ["DaikinAc", "MitsubishiAc"] : [];
const nec = (a, c) => [9000, -4500, ...[a, a ^ 255, c, c ^ 255].flatMap((b) => [...Array(8).keys()].flatMap((i) => [562, (b >> i) & 1 ? -1687 : -562])), 562];
const RAW = [3400, -1700, 430, -1270, 430, -430, 430, -430, 430];
const FORM = ["timings", "modulation", "protocol", "address", "command", "data"];
export function createIrMock() {
  const presets = [{ id: 1, name: "TV power", ...(PROTOCOLS.length ? { protocol: "NEC", address: 4, command: 8 } : { timings: nec(4, 8), modulation: 38000 }), times: 1 }, { id: 2, name: "Fan speed 2", timings: RAW, modulation: 36000, times: 3 }];
  const cfg = { irDuty: 33, irIdle: 10, irJoin: 100, irMute: 50, irRxHz: 38000, irRxPub: false };
  const st = { tx: true, rx: true, state: "idle", preset: "New preset", name: "", max: 24, bytes: 1024, maxBytes: 49152, storage: true, learned: false, last: 0, sent: 41, received: 12, errors: 0, err: "" };
  if (PROTOCOLS.length) presets.push({ id: 3, name: "Air conditioner", protocol: "DaikinAc", data: "11DA2700C50000D711DA27004200005411DA27000039280000A0000006600000C1000079", times: 1 });
  let next = presets.length + 1, last = null, timer, turn = 0;
  const badCode = (b) => (!b?.protocol ? (Array.isArray(b?.timings) && b.timings[0] > 0 ? "" : "badTimings") : !PROTOCOLS.length ? "noProtocols" : b.timings || !(DATA_PROTOCOLS.includes(b.protocol) ? b.data : PROTOCOLS.includes(b.protocol) && b.address >= 0 && b.command >= 0) ? "badCode" : "");
  const received = () => {
    const key = [8, 9, 0][turn++ % 3], timings = (key ? nec(4, key) : RAW).map((x) => x + 20);
    const p = key ? presets.find((x) => x.protocol === "NEC" && x.address === 4 && x.command === key) : null;
    return { timings, modulation: cfg.irRxHz, ...(key && PROTOCOLS.length ? { protocol: "NEC", address: 4, command: key } : {}), ...(p ? { preset: p.id, name: p.name } : {}) };
  };
  const clients = new Set();
  const status = () => ({ ...st, count: presets.length, listen: cfg.irRxPub || st.state === "learning" });
  const sse = (ev, o) => clients.forEach((c) => c.write(`event: ${ev}\ndata: ${JSON.stringify(o)}\n\n`));
  const push = () => sse("ir_status", status());
  const find = (b) => presets.find((p) => p.id === (typeof b === "number" ? b : b && b.id));
  const CODES = { notFound: 404, noLast: 404, unknownCmd: 404, nameUsed: 409 };

  function command(cmd, b) {
    let bad;
    const fail = (reason) => { st.err = reason; st.errors++; st.state = "error"; return { event: "error", cmd, reason }; };
    const ok = (o) => { st.err = ""; if (st.state === "error") st.state = "idle"; return o; };
    const p = find(b);
    switch (cmd) {
      case "send": if ((bad = badCode(b))) return fail(bad); st.sent++; return ok({ event: "sending" });
      case "run": if (!p) return fail("notFound"); st.sent++; return ok({ event: "sending", id: p.id });
      case "learn":
        clearTimeout(timer);
        if (b === false) { st.state = "idle"; return ok({ event: "learnStopped" }); }
        st.state = "learning"; st.learned = false;
        timer = setTimeout(() => { last = received(); Object.assign(st, { state: "learned", learned: true, last: last.timings.length }); st.received++; sse("ir_event", { event: "learned", n: last.timings.length }); push(); }, 2000);
        return ok({ event: "learning" });
      case "save": {
        if (b?.id && !p) return fail("notFound");
        if (b?.name && presets.some((x) => x.name === b.name && x !== p)) return fail("nameUsed");
        if (!p && !b?.timings && !b?.protocol) return fail("noLast");
        if ((b.timings || b.protocol) && (bad = badCode(b))) return fail(bad);
        const t = p || { id: next++, times: 1 };
        if (b.timings || b.protocol) FORM.forEach((k) => delete t[k]); // the new code replaces the old one, of any type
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
        else out({ status: { ...status(), protocols: PROTOCOLS, dataProtocols: DATA_PROTOCOLS }, settings: cfg, export: { presets }, presets: presets.map(({ timings, data, ...x }) => ({ modulation: 38000, ...x, n: timings ? timings.length : 67 })) }[name] || { event: "error", cmd: name, reason: "unknownCmd" });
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
