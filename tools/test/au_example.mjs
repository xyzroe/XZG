// example.json of the automation component for the host tests: AU_EXAMPLE, managed_components, sibling checkout, else fetched
// by tools/test/fetch_deps.sh (pinned tag). Throws with "cannot fetch ..." when none is available; a test must never pass without it.
import { execFileSync } from "node:child_process";
import path from "node:path";
import { fileURLToPath } from "node:url";
export function auExample() {
  try { return execFileSync(path.join(path.dirname(fileURLToPath(import.meta.url)), "fetch_deps.sh"), ["automation"], { encoding: "utf8", stdio: ["ignore", "pipe", "inherit"] }).trim(); }
  catch { console.error("FAIL: automation example.json unavailable (see the message above)"); process.exit(2); }
}
