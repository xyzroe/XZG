// Hardware proof (a): board detection with esptool-js 0.7.1 + docs/assets/javascripts/installer-detect.js (the page's connect()
// and detect()) on a real board. Read-only: ROM bootloader + stub, chip/eFuse/MAC/flash id/partition table; writes nothing.
// usage: node detect_hw.mjs /dev/cu.usbserial-XXXX   (then the board is hard-reset into its firmware)
import * as E from "esptool-js";
import { createRequire } from "module";
import { WebSerialPort } from "./webserial-node.mjs";
const D = createRequire(import.meta.url)("../../docs/assets/javascripts/installer-detect.js");
const port = await WebSerialPort.create(process.argv[2]);
const t0 = Date.now();
let c;
try {
  c = await D.connect(E, port, { onTry: (n, b) => console.error(`try ${n} @ ${b}`) });
} catch (e) {
  console.log(JSON.stringify({ ok: false, error: e.message, seconds: (Date.now() - t0) / 1000 }));
  process.exit(2);
}
const det = await D.detect(c.loader, { readTable: true });
const keys = ["esp32-4mb", "esp32-8mb", "esp32-16mb", "esp32s3-4mb", "esp32s3-8mb", "esp32s3-16mb", "esp32s3-8mb-octal", "esp32s3-16mb-octal", "esp32-4mb-solo"];
console.log(JSON.stringify({ ok: true, baud: c.baud, seconds: (Date.now() - t0) / 1000, ...det, flashId: "0x" + (det.flashId >>> 0).toString(16),
  pick: D.pickVariant(det, keys), legacyPick: D.pickVariant(det, ["esp32"]) }));
await c.loader.after("hard_reset");
await c.transport.disconnect();
process.exit(0);
