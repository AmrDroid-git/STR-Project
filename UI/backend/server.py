#!/usr/bin/env python3
"""
server.py - Serveur local de l'interface web AI Smart Airport.

    python server.py                 # http://127.0.0.1:8000
    python server.py --port 9000 --no-browser

Aucune dependance externe (bibliotheque standard seulement). Le serveur :
  - sert la page (dossier ../frontend)
  - lance / arrete la simulation (les 4 noeuds C, B, D, A) et relaie leurs evenements
  - propose la compilation des noeuds C si besoin
"""
import argparse
import json
import mimetypes
import os
import sys
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

import config
import runner

FRONT = os.path.join(config.ROOT, "frontend")
RUNNER = runner.Runner()


class Handler(BaseHTTPRequestHandler):
    server_version = "AISmartAirportUI/1.0"

    def log_message(self, fmt, *args):            # pas de bruit dans la console
        pass

    # ---- utilitaires ----
    def _json(self, obj, code=200):
        data = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def _body(self):
        n = int(self.headers.get("Content-Length") or 0)
        if n <= 0 or n > 65536:
            return {}
        try:
            return json.loads(self.rfile.read(n).decode("utf-8"))
        except ValueError:
            return {}

    def _static(self, path):
        rel = "index.html" if path in ("", "/") else path.lstrip("/")
        full = os.path.normpath(os.path.join(FRONT, rel))
        if not full.startswith(FRONT + os.sep) and full != FRONT or not os.path.isfile(full):
            self.send_error(404, "Introuvable")
            return
        ctype = mimetypes.guess_type(full)[0] or "application/octet-stream"
        with open(full, "rb") as f:
            data = f.read()
        self.send_response(200)
        self.send_header("Content-Type", ctype + ("; charset=utf-8" if ctype.startswith("text/") or ctype.endswith("javascript") else ""))
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    # ---- routes ----
    def do_GET(self):
        u = urlparse(self.path)
        if u.path == "/api/info":
            return self._json({"defaults": config.DEFAULTS, "limits": config.LIMITS,
                               "policies": config.POLICIES, "status": runner.install_status()})
        if u.path == "/api/events":
            q = parse_qs(u.query)
            job = RUNNER.job
            try:
                jid = int(q.get("job", ["0"])[0])
                since = int(q.get("since", ["0"])[0])
            except ValueError:
                return self._json({"error": "parametres invalides"}, 400)
            if job is None or job.id != jid:
                return self._json({"events": [], "next": since, "status": "unknown"})
            events, nxt = job.get(since)
            return self._json({"events": events, "next": nxt, "status": job.status})
        if u.path.startswith("/api/"):
            return self._json({"error": "route inconnue"}, 404)
        return self._static(u.path)

    def do_POST(self):
        u = urlparse(self.path)
        body = self._body()
        if u.path == "/api/run":
            st = runner.install_status()
            if not st["built"]:
                return self._json({"error": "noeuds non compiles", "status": st}, 409)
            job = RUNNER.start_run(config.clean(body.get("config", body)))
            return self._json({"job": job.id})
        if u.path == "/api/compare":
            st = runner.install_status()
            if not st["built"]:
                return self._json({"error": "noeuds non compiles", "status": st}, 409)
            cfg = config.clean(body.get("config", {}))
            pols = [p for p in body.get("policies", []) if p in config.POLICIES] or ["ia", "edf", "fifo"]
            try:
                reps = max(1, min(5, int(body.get("reps", 1))))
            except (TypeError, ValueError):
                reps = 1
            job = RUNNER.start_compare(cfg, pols, reps)
            return self._json({"job": job.id})
        if u.path == "/api/stop":
            RUNNER.stop()
            return self._json({"ok": True})
        if u.path == "/api/build":
            ok, out = runner.build()
            return self._json({"ok": ok, "output": out, "status": runner.install_status()})
        return self._json({"error": "route inconnue"}, 404)


def main():
    ap = argparse.ArgumentParser(description="Interface web AI Smart Airport")
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--no-browser", action="store_true", help="ne pas ouvrir le navigateur")
    args = ap.parse_args()

    srv = None
    for port in range(args.port, args.port + 15):
        try:
            srv = ThreadingHTTPServer((args.host, port), Handler)
            break
        except OSError:
            continue
    if srv is None:
        print("Aucun port libre entre %d et %d." % (args.port, args.port + 14))
        return 1
    srv.daemon_threads = True
    url = "http://%s:%d/" % (args.host, srv.server_address[1])

    st = runner.install_status()
    print("=" * 60)
    print(" AI Smart Airport - interface web")
    print(" Adresse : " + url)
    print(" Noeuds C compiles : %s" % ("oui" if st["built"] else "NON (la page proposera de compiler)"))
    print(" Modele joblib     : %s" % ("oui" if st["model"] else "ABSENT (mettez-le dans UI/nodes/)"))
    print(" Python IA (numpy/joblib/scikit-learn) : %s" % ("oui" if st["deps_ok"] else "INCOMPLET -> pip install numpy joblib scikit-learn"))
    print(" Ctrl+C pour arreter.")
    print("=" * 60)
    if not args.no_browser:
        threading.Timer(0.8, lambda: webbrowser.open(url)).start()
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        RUNNER.stop()
        srv.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
