// Minimal Web Serial `SerialPort` on top of node-serialport, so esptool-js (browser library) runs unchanged in Node
// against real boards. Test helper only (tests/installer/*.mjs); the page uses the browser's navigator.serial.
import { SerialPort as NodePort } from "serialport";
export class WebSerialPort {
  constructor(path) { this.path = path; this.readable = null; this.writable = null; this._p = null; this._info = {}; }
  // real USB VID/PID (esptool-js picks the reset sequence from it: 0x303a = USB-Serial-JTAG, else classic RTS/DTR)
  static async create(path) {
    const w = new WebSerialPort(path), l = (await NodePort.list()).find(p => p.path === path || p.path === path.replace("/cu.", "/tty."));
    if (l && l.vendorId) w._info = { usbVendorId: parseInt(l.vendorId, 16), usbProductId: parseInt(l.productId, 16) };
    return w;
  }
  getInfo() { return this._info; }
  async open({ baudRate }) {
    this._p = new NodePort({ path: this.path, baudRate, autoOpen: false, hupcl: false });
    await new Promise((ok, ko) => this._p.open(e => (e ? ko(e) : ok())));
    const p = this._p;
    this.readable = new ReadableStream({
      start(c) {
        let open = true;
        p.on("data", d => { if (open) c.enqueue(new Uint8Array(d)); });
        p.on("close", () => { if (open) { open = false; try { c.close(); } catch (e) {} } });
        this._stop = () => { open = false; };
      },
      cancel() { this._stop && this._stop(); },
    });
    this.writable = new WritableStream({ write: chunk => new Promise((ok, ko) => p.write(Buffer.from(chunk), e => (e ? ko(e) : p.drain(ok)))) });
  }
  async setSignals(s) {
    const o = {};
    if ("dataTerminalReady" in s) o.dtr = s.dataTerminalReady;
    if ("requestToSend" in s) o.rts = s.requestToSend;
    if ("break" in s && s.break !== undefined) o.brk = s.break;
    await new Promise((ok, ko) => this._p.set(o, e => (e ? ko(e) : ok())));
  }
  async close() {
    const p = this._p; this._p = null;
    if (p && p.isOpen) await new Promise(ok => p.close(() => ok()));
    this.readable = this.writable = null;
  }
}
