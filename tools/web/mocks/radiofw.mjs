// Radio firmware flashing without hardware: /api/radiofw/* + the SSE event radio_fw (contract: zbfw PLAN §7).
// A job runs check -> enter -> erase -> write (pct rising) -> verify -> done in ~10 s. A URL or file name with "fail"
// ends in state error at about 60 %. mock-full: radioInfo has an EFR32MG21 (ZB-GW03) on uart1 and a CC2652P7 on uart2.
const RADIO = {
  1: { uart: 1, role: "ezsp", ok: true, busy: false, valid: true, type: "ezsp", model: "EFR32MG21", series: "EFR32MG21", radio: "EFR32MG21", board: "ZB-GW03", fwType: "coordinator", fwVer: "7.4.5.0", fw: "7.4.5.0", bootloader: "1.09.01", proto: "13", stackType: 2, ieee: "84:BA:20:FF:FE:11:22:33", rtt: 12, updated: true, age: 5 },
  2: { uart: 2, role: "zstack", ok: true, busy: false, valid: true, type: "znp", model: "CC2652P7", fwType: "coordinator", fwVer: "20240710", fw: "20240710", proto: "2.7.1", product: 1, transport: 2, ieee: "00:12:4B:00:2E:12:43:C3", rtt: 3, updated: true, age: 5 },
};
const AFTER = { coordinator: { 1: "ezsp", 2: "zstack" }, router: "raw", thread: "raw", multipan: "raw" };
export function createRadioFwMock() {
  const clients = new Set();
  let st = { state: "idle", uart: 0, pct: 0, done: 0, total: 0, msg: "" }, tmr;
  const sse = () => clients.forEach((c) => c.write(`event: radio_fw\ndata: ${JSON.stringify(st)}\n\n`));
  const json = (res, code, o) => { res.writeHead(code, { "Content-Type": "application/json", "Cache-Control": "no-store" }); res.end(JSON.stringify(o)); };
  const check = (kind, size) => ({ kind, family: kind === "hex" ? "704K" : kind === "gbl" ? "MG21" : "", size, crc32: "1a2b3c4d", blPin: 15, blLevel: 0, blEnabled: true, signed: false, encrypted: false, err: "", warn: "" });
  // runs the job; cb(final status) when it ends (uploads answer with it)
  function run(uart, src, o, cb) {
    const total = o.size || 300000, fail = /fail/i.test(o.name || ""), steps = ["check", "enter", "erase", ...Array(12).fill("write"), "verify", "done"];
    st = { state: "check", uart, src, pass: "write", pct: 0, done: 0, total, msg: "", check: check(o.kind, total), chip: RADIO[uart].series || RADIO[uart].model };
    let i = 0;
    clearInterval(tmr);
    tmr = setInterval(() => {
      const s = steps[++i], w = steps.slice(0, i + 1).filter((x) => x === "write").length;
      st.pct = s === "write" ? Math.round((w / 12) * 100) : s === "verify" || s === "done" ? 100 : 0;
      st.done = Math.round((st.pct / 100) * total);
      st.state = s;
      if (fail && st.pct >= 60) Object.assign(st, { state: "error", msg: "write failed at 0x" + st.done.toString(16) + " (no answer from the bootloader)" });
      if (st.state === "done") {
        const a = AFTER[o.type] || "raw";
        st.after = { role: typeof a === "string" ? a : a[uart], baud: +o.baud || 115200 };
      }
      sse();
      if (st.state === "done" || st.state === "error") { clearInterval(tmr); cb && cb(st); }
    }, 650);
    sse();
  }
  return {
    attachSse(res) { clients.add(res); res.on("close", () => clients.delete(res)); },
    handle(req, res, u, mock) {
      const q = u.searchParams, p = u.pathname;
      if (mock === "full" && req.method === "GET" && p === "/api" && q.get("action") === "1" && q.get("param") === "radioInfo") {
        const n = +q.get("uart") || 1;
        json(res, 200, { ...RADIO[n], busy: st.uart === n && !/idle|done|error/.test(st.state) });
        return true;
      }
      if (mock === "full" && req.method === "GET" && p === "/api" && q.get("action") === "0" && q.get("page") === "3") { // UARTs page settings (not in the fixtures)
        json(res, 200, { uart1TcpPort: 6638, uart2TcpPort: 6639, uart1On: true, uart2On: true, uart1Role: 2, uart2Role: 1, uart1Baud: 115200, uart2Baud: 115200, uart1Mode: 0, uart2Mode: 0 });
        return true;
      }
      if (!p.startsWith("/api/radiofw/")) return false;
      const cmd = p.slice(13), busy = !/idle|done|error/.test(st.state);
      if (cmd === "status") return json(res, 200, st), true;
      if (req.method !== "POST") return json(res, 405, { error: "method" }), true;
      if (req.headers["x-confirm"] !== "radio") return json(res, 403, { error: "confirm" }), true;
      let size = 0;
      const body = [];
      req.on("data", (c) => { size += c.length; if (cmd === "start") body.push(c); });
      req.on("end", () => {
        const uart = +q.get("uart") || 1;
        if (cmd === "abort") { clearInterval(tmr); if (busy) Object.assign(st, { state: "error", msg: "aborted" }), sse(); return json(res, 200, { ok: true }); }
        if (busy) return json(res, 409, { error: "busy" });
        if (cmd === "start") {
          let b;
          try { b = JSON.parse(Buffer.concat(body).toString()); } catch { return json(res, 400, { error: "json" }); }
          if (!/^https:\/\//.test(b.url || "")) return json(res, 400, { error: "https only" });
          run(uart, "url", { name: b.url, kind: b.kind, type: b.type, baud: b.baud });
          return json(res, 202, { ok: true });
        }
        if (cmd === "upload") {
          const o = { name: q.get("name") || "", kind: q.get("kind"), type: q.get("type"), baud: q.get("baud"), size };
          if (q.get("pass") === "check") return json(res, 200, { state: "idle", uart, src: "upload", pass: "check", pct: 0, done: size, total: size, msg: "", check: check(o.kind, size) });
          if (o.kind === "hex" && !/^[0-9a-f]{8}$/i.test(q.get("crc") || "")) return json(res, 400, { error: "crc missing" });
          o.name = process.env.XZG_RADIOFW_FAIL ? "fail" : "";
          return run(uart, "upload", o, (s) => json(res, s.state === "done" ? 200 : 500, s)), undefined;
        }
        json(res, 404, { error: "unknown" });
      });
      return true;
    },
  };
}
