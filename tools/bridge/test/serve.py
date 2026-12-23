#!/usr/bin/env python3
"""Release server for tests in the LAN (plain http), same paths as GitHub releases.
usage: serve.py ROOT [--port 8133]
ROOT/download/<tag>/ = output of tools/release/make_release.py; ROOT/latest.txt = tag behind /latest/download/<file>.
ROOT/ctl.txt (read on every request): "<part of a file name> flip|slow|cut|404" damages matching downloads.
Build with -D XZG_RELEASE_BASE=http://<this host>:<port>. Log: ROOT/srv.log"""
import argparse, http.server, os, time

ap = argparse.ArgumentParser()
ap.add_argument("root")
ap.add_argument("--port", type=int, default=8133)
a = ap.parse_args()
R = os.path.abspath(a.root)


def text(name):
    try:
        return open(os.path.join(R, name)).read().strip()
    except OSError:
        return ""


class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        p = self.path.split("?")[0].lstrip("/")
        if p.startswith("latest/download/"):
            p = "download/%s/%s" % (text("latest.txt"), p.split("/")[-1])
        c = text("ctl.txt").split()
        mode = c[1] if len(c) == 2 and c[0] in p else ""
        f = os.path.normpath(os.path.join(R, p))
        if not f.startswith(R + "/download/") or not os.path.isfile(f) or mode == "404":
            self.log_message("404 %s", p)
            return self.send_error(404)
        d = bytearray(open(f, "rb").read())
        if mode == "flip":
            d[len(d) // 2] ^= 0xFF
        self.log_message("200 %s %s", p, mode)
        self.send_response(200)
        self.send_header("Content-Length", str(len(d)))
        self.end_headers()
        try:
            for i in range(0, len(d), 16384):
                if mode == "cut" and i > len(d) // 3:
                    self.connection.close()
                    return
                self.wfile.write(d[i:i + 16384])
                if mode == "slow":
                    time.sleep(0.25)
            self.log_message("sent %s", p)
        except OSError:
            self.log_message("client gone at %d of %s", i, p)

    def log_message(self, f, *args):
        with open(os.path.join(R, "srv.log"), "a") as o:
            o.write("%s %s %s\n" % (time.strftime("%H:%M:%S"), self.client_address[0], f % args))


http.server.ThreadingHTTPServer(("0.0.0.0", a.port), H).serve_forever()
