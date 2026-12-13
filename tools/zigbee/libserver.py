#!/usr/bin/env python3
"""libserver.py - local test server for the xzg_zigbee device library (http.server + ETag).

Serves a dbgen.py output directory. The device is pointed at it with zbLibUrl = http://<host>:<port>
and fetches <zbLibUrl>/v2/index.json -> v2/m/<manufacturer>.json -> v2/d/<content>.json; firmware before
the v2 client reads <zbLibUrl>/v1/index.json and v1/<hash>.json. A dbgen.py/dbci.py output has both, so
one server feeds old and new devices during the transition (docs/ZIGBEE_LIBRARY.md).

  python3 tools/zigbee/dbgen.py --out /tmp/zbdb
  python3 tools/zigbee/libserver.py --dir /tmp/zbdb --port 8099
  curl -i http://127.0.0.1:8099/v2/index.json                           -> 200 + ETag
  curl -i -H 'If-None-Match: "<etag>"' http://127.0.0.1:8099/v1/index.json   -> 304

Every file gets a strong ETag (sha256 of the content); answers carry Cache-Control: no-cache, so a
changed file is noticed on the next If-None-Match request. Host only, standard library only.
"""
import argparse
import hashlib
import http.server
import os
import socket
import sys
import threading

etag_cache = {}          # path -> (mtime_ns, size, etag)
lock = threading.Lock()


def etag_of(path):
    st = os.stat(path)
    key = (st.st_mtime_ns, st.st_size)
    with lock:
        hit = etag_cache.get(path)
        if hit and hit[0] == key:
            return hit[1]
    with open(path, "rb") as f:
        etag = '"%s"' % hashlib.sha256(f.read()).hexdigest()[:32]
    with lock:
        etag_cache[path] = (key, etag)
    return etag


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "xzg-zigbee-libserver/1.0"

    def do_GET(self):
        self.serve(True)

    def do_HEAD(self):
        self.serve(False)

    def serve(self, body):
        path = self.path.split("?", 1)[0].split("#", 1)[0]
        full = os.path.normpath(os.path.join(self.server.root, path.lstrip("/")))
        if not full.startswith(self.server.root + os.sep) or not os.path.isfile(full):
            self.send_error(404, "Not Found")
            self.log_message("404 %s", path)
            return
        try:
            etag = etag_of(full)
            data = open(full, "rb").read() if body else b""
        except OSError:
            self.send_error(404, "Not Found")
            return
        inm = self.headers.get("If-None-Match")
        if inm and any(x.strip() in (etag, "W/" + etag, "*") for x in inm.split(",")):
            self.send_response(304)
            self.send_header("ETag", etag)
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            self.log_message("304 %s", path)
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)) if body else str(os.path.getsize(full)))
        self.send_header("ETag", etag)
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        if body:
            self.wfile.write(data)
        self.log_message("200 %s %d bytes", path, len(data))

    def log_message(self, fmt, *args):
        if not self.server.quiet:
            sys.stderr.write("%s %s %s\n" % (self.log_date_time_string(), self.address_string(), fmt % args))


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dir", required=True, help="directory to serve (dbgen.py --out)")
    ap.add_argument("--host", default="0.0.0.0", help="bind address (default 0.0.0.0: reachable from the device)")
    ap.add_argument("--port", type=int, default=8099)
    ap.add_argument("--quiet", action="store_true", help="no request log")
    a = ap.parse_args()
    root = os.path.abspath(a.dir)
    for v in ("v1", "v2"):
        if not os.path.isfile(os.path.join(root, v, "index.json")):
            print("warning: %s/%s/index.json not found (run dbgen.py --out %s first)" % (root, v, root), file=sys.stderr)
    Server.root = root
    Server.quiet = a.quiet
    httpd = Server((a.host, a.port), Handler)
    host, port = httpd.server_address[:2]
    shown = socket.gethostname() if host == "0.0.0.0" else host
    print("zigbee library server: http://%s:%d/v2/index.json (+ v1)  (zbLibUrl = http://<this host>:%d, dir %s)" % (shown, port, port, root), flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
