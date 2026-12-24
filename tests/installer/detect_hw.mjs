// Hardware proof (a): board detection with esptool-js 0.7.1 + docs/assets/javascripts/installer-detect.js on a real board.
// Read-only: ROM bootloader + stub, reads chip/eFuse/MAC/flash id and the partition table at 0x8000; writes nothing.
// usage: node detect_hw.mjs /dev/cu.usbserial-XXXX [variants.json]   (then the board is hard-reset into its firmware)
import { ESPLoader, Transport } from "esptool-js";
import { createRequire } from "module";
import { WebSerialPort } from "./webserial-node.mjs";
const D = createRequire(import.meta.url)("../../docs/assets/javascripts/installer-detect.js");
const port = await WebSerialPort.create(process.argv[2]);
const transport = new Transport(port, false);
const loader = new ESPLoader({ transport, baudrate: 115200, romBaudrate: 115200, terminal: { clean() {}, writeLine() {}, write() {} } });
await loader.main();
const det = await D.detect(loader, { readTable: true });
const keys = ["esp32-4mb", "esp32-8mb", "esp32-16mb", "esp32s3-4mb", "esp32s3-8mb", "esp32s3-16mb", "esp32s3-8mb-octal", "esp32s3-16mb-octal"];
const pick = D.pickVariant(det, keys), legacy = D.pickVariant(det, ["esp32"]);
console.log(JSON.stringify({ ...det, flashId: "0x" + (det.flashId >>> 0).toString(16), pick, legacyPick: legacy }, null, 1));
await loader.after("hard_reset");
await transport.disconnect();
process.exit(0);
