#!/usr/bin/env python3
"""Local plain-HTTP server for the bridge hardware dry run (NOT for production).

Serves /manifest.json (schema 1, generated from the real app image) and /<app file>.
Usage: serve.py [--bin PATH] [--port 8080] [--project XZG_esp-idf]
Then point the bridge at it (http is accepted only via the runtime override):
  status page:  http://<bridge-ip>/?manifest=http://<this-host>:8080/manifest.json
  or NVS:       namespace "bridge", key "manifest_url" (string)
"""
import argparse, hashlib, http.server, json, os, time

ap = argparse.ArgumentParser()
ap.add_argument("--bin", default=os.path.expanduser("~/xzg_development/XZG_esp-idf/build/XZG_esp-idf.bin"))
ap.add_argument("--port", type=int, default=8080)
ap.add_argument("--bind", default="0.0.0.0")
ap.add_argument("--project", default="XZG_esp-idf")
ap.add_argument("--corrupt-at", type=int, default=-1, help="flip one byte of the served image at this offset (manifest keeps the good SHA-256), for the bad-image test")
a = ap.parse_args()

data = open(a.bin, "rb").read()
name = os.path.basename(a.bin)
ver = data[48:80].split(b"\0")[0].decode(errors="replace")
manifest = {"schema": 1, "chip": "esp32", "ts": int(time.time()), "version": ver or "local", "tag": "local-test",
            "project": a.project,
            "app": {"file": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()},
            "fs": {"rev": "none", "file": "littlefs.bin", "size": 8192, "sha256": "0" * 64}}
mbody = json.dumps(manifest, indent=1).encode()
served = bytearray(data)
if a.corrupt_at >= 0:
    served[a.corrupt_at] ^= 0xFF
served = bytes(served)


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        path = self.path.split("?")[0]
        if path.endswith("/manifest.json"):
            body, ctype = mbody, "application/json"
        elif path.endswith("/" + name):
            body, ctype = served, "application/octet-stream"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


print(f"serving {name} ({len(data)} B, sha256 {manifest['app']['sha256'][:16]}...) on http://{a.bind}:{a.port}/manifest.json")
http.server.ThreadingHTTPServer((a.bind, a.port), H).serve_forever()
