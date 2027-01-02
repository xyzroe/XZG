// #442: the restart-timeout modal links to the loader page. node tools/test/ldr_fail_ui_test.mjs
import fs from "node:fs";
const src = fs.readFileSync(new URL("../../websrc/js/functions.js", import.meta.url), "utf8");
const en = JSON.parse(fs.readFileSync(new URL("../../websrc/json/en.json", import.meta.url), "utf8"));
const ok = /href: "\/", text: i18next\.t\("md\.esp\.rst\.ldr"\)/.test(src) && typeof en.md.esp.rst.ldr === "string" && !/ldrFail|api\/loader\/status/.test(src);
console.log((ok ? "PASS" : "FAIL") + " timeout modal loader link");
process.exit(ok ? 0 : 1);
