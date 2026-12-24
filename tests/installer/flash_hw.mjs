// Hardware proof (b): the page's flash path (installer-detect.js connect() + detect() + checkVariant() + install()) with
// esptool-js 0.8.0 on a real board, using the released images of the `installer` branch. WRITES THE FLASH.
// usage: node flash_hw.mjs <port> <tag> [--erase] [--variant <v>]
//   default: variant = pickVariant(detection), settings kept (no erase); --erase = clean install like the page's default.
// Afterwards: python3 capture_boot.py <port> 40 out.log && node parse_log.mjs out.log (the page's boot-log reset + parser).
import * as E from "esptool-js";
import { createRequire } from "module";
import { WebSerialPort } from "./webserial-node.mjs";
const D = createRequire(import.meta.url)("../../docs/assets/javascripts/installer-detect.js");
const [path, tag] = process.argv.slice(2), erase = process.argv.includes("--erase");
const vi = process.argv.indexOf("--variant"), forced = vi > 0 ? process.argv[vi + 1] : null;
const t0 = Date.now(), T = () => ((Date.now() - t0) / 1000).toFixed(1) + "s";
const idx = await (await fetch(D.RAW_INSTALLER + "index.json")).json();
const rel = idx.releases.find(r => r.tag === tag);
if (!rel) throw new Error("no release " + tag);
const port = await WebSerialPort.create(path);
const c = await D.connect(E, port, {});
const det = await D.detect(c.loader, { readTable: true });
const keys = D.sortVariants(Object.keys(rel.manifests)), pick = D.pickVariant(det, keys), variant = forced || pick.variant;
const chk = D.checkVariant(det, variant);
console.log(T(), "board:", det.description, det.flashMB + " MB", "psram", det.psramMB, det.psramOctal ? "octal" : "", "-> pick", JSON.stringify(pick), "use", variant, JSON.stringify(chk));
if (!variant || chk.level === "block") { await c.loader.after("hard_reset"); await c.transport.disconnect(); console.log("REFUSED"); process.exit(3); }
const man = await (await fetch(rel.manifests[variant].manifest)).json(), build = D.manifestBuild(man, det);
const parts = [];
for (const p of build.parts) parts.push({ offset: p.offset, name: p.path.split("/").pop(), data: new Uint8Array(await (await fetch(p.path)).arrayBuffer()) });
console.log(T(), "downloaded", parts.map(p => `${p.name}@0x${p.offset.toString(16)}=${p.data.length}`).join(" "));
let last = -1;
await D.install(c.loader, parts, { eraseAll: erase, onPhase: ph => console.log(T(), "phase", ph),
  onProgress: f => { const p = Math.floor(f * 10); if (p !== last) { last = p; process.stdout.write(p * 10 + "% "); } } });
console.log("\n" + T(), "written + MD5 verified at", c.baud, "baud");
await c.transport.disconnect();  // the page then resets and reads the boot log (findDevice)
process.exit(0);
