// DEV ONLY (never shipped): fixtures for /dash?mock=full|minimal|degraded.
// Injected by tools/web/devserver.mjs and new-dash/proto2/server.mjs together with window.__FX (proto2/fixtures.json).
// Patches fetch()/EventSource before dash.js runs, so websrc/js/dash.js contains no mock code.
(() => {
  const name = new URLSearchParams(location.search).get("mock");
  const all = window.__FX || {};
  const fx = all[name] || all.full || {};
  const logs = (fx.logs || []).slice().reverse();
  const realFetch = window.fetch.bind(window);
  window.fetch = (u, o) => {
    const m = /\/api\?action=1&param=(\w+)/.exec(String(u));
    if (!m) return realFetch(u, o);
    const v = { root: fx.root, chip: fx.chip, radioInfo: fx.radioInfo }[m[1]];
    return Promise.resolve(new Response(JSON.stringify(v === undefined ? {} : v), { status: 200, headers: { "Content-Type": "application/json" } }));
  };
  class FakeES {
    constructor(url) {
      this.url = url;
      this.t0 = setTimeout(() => {
        // no fixture logs = simulate a disabled log sink (stream never opens)
        if (url.includes("log-stream") && !logs.length) return this.onerror && this.onerror();
        this.onopen && this.onopen();
        if (!url.includes("log-stream")) return;
        let i = 0;
        const send = () => {
          const x = logs[i++ % logs.length], c = x.lvl === "err" ? "E" : x.lvl === "warn" ? "W" : "I";
          const k = x.msg.indexOf(": ");
          this.onmessage && this.onmessage({ data: `${c} (1) ${k > 0 ? x.msg.slice(0, k) : "mock"}: ${k > 0 ? x.msg.slice(k + 2) : x.msg}` });
        };
        logs.forEach(send);
        this.t = setInterval(send, 4000);
      }, 50);
    }
    addEventListener() {}
    close() { clearTimeout(this.t0); clearInterval(this.t); }
  }
  window.EventSource = FakeES;
})();
