// Hardware proof (b): hard-reset the board over USB (RTS/DTR, like the page after a flash) and read the boot log from the
// console for N seconds, then parse it with installer-detect.js parseBootLog(). Read-only.
// usage: node bootlog_hw.mjs <port> [seconds=20] [logfile]
import { createRequire } from "module";
import { writeFileSync } from "fs";
import { WebSerialPort } from "./webserial-node.mjs";
const D = createRequire(import.meta.url)("../../docs/assets/javascripts/installer-detect.js");
const [path, secs = "20", out] = process.argv.slice(2);
const port = await WebSerialPort.create(path);
await port.open({ baudRate: 115200 });
const usbJtag = port.getInfo().usbVendorId === 0x303a;
// same sequence as the page (installer.js resetAndListen): EN low (RTS) with IO0 high (DTR off), then release
await port.setSignals({ dataTerminalReady: false, requestToSend: true });
await new Promise(r => setTimeout(r, 120));
await port.setSignals({ dataTerminalReady: false, requestToSend: false });
const reader = port.readable.getReader(), dec = new TextDecoder();
let text = "", end = Date.now() + secs * 1000;
const t = setTimeout(() => reader.cancel(), secs * 1000);
while (Date.now() < end) { const { value, done } = await reader.read(); if (done) break; text += dec.decode(value, { stream: true }); }
clearTimeout(t);
if (out) writeFileSync(out, text);
console.log(JSON.stringify({ usbJtag, bytes: text.length, parsed: D.parseBootLog(text) }, null, 1));
await port.close();
process.exit(0);
