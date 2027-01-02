// #436: a checked but disabled (dependent) checkbox must still be sent on save. Pure node, no DOM library:
// the real selector and value expression are taken from websrc/js/functions.js and run against a tiny stub.
import fs from "node:fs";
const src = fs.readFileSync(new URL("../../websrc/js/functions.js", import.meta.url), "utf8");
const m = src.match(/\.find\("(input\[type=checkbox\]:disabled:checked, input\[type=checkbox\]:not\(:checked\))"\)[^\n]*\n\s*\.each\(function \(\) \{\n\s*(if \(this\.name\) data \+= [^\n]*;)/);
let fails = 0; const ck = (n, c) => { console.log((c ? "PASS " : "FAIL ") + n); if (!c) fails++; };
ck("handler found in functions.js", !!m);
if (m) {
  const sel = m[1].split(", ");
  // boxes: [name, checked, disabled]; jQuery serialize() sends enabled checked ones as name=on
  const boxes = [["mqttEnable", 0, 0], ["mqttDiscovery", 1, 1], ["mqttHomed", 1, 1], ["wgMakeDefault", 0, 1], ["autoIns", 1, 0]];
  const match = (b, s) => s.includes(":disabled:checked") ? b[1] && b[2] : !b[1];
  const fn = new Function("box", "data", "encodeURIComponent", "return (function(){" + m[2].replace(/this\./g, "box.") + " return data;})()");
  let extra = "";
  for (const b of boxes) if (sel.some((s) => match(b, s))) extra = fn({ name: b[0], checked: !!b[1] }, extra, encodeURIComponent);
  ck("disabled+checked sent as on", /&mqttDiscovery=on/.test(extra) && /&mqttHomed=on/.test(extra));
  ck("unchecked sent as off (disabled or not)", /&mqttEnable=off/.test(extra) && /&wgMakeDefault=off/.test(extra));
  ck("enabled+checked not duplicated", !/autoIns/.test(extra));
}
process.exit(fails ? 1 : 0);
