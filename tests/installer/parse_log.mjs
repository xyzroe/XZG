// Hardware proof (b), parse side: run installer-detect.js parseBootLog() on a captured boot log.
import { createRequire } from "module";
import { readFileSync } from "fs";
const D = createRequire(import.meta.url)("../../docs/assets/javascripts/installer-detect.js");
const r = D.parseBootLog(readFileSync(process.argv[2], "latin1"));
console.log(JSON.stringify({ ...r, urls: D.deviceUrls(r) }));
