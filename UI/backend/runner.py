"""
runner.py - Lance les 4 noeuds (C, B, D puis A), lit leur sortie et range les
evenements dans un "job" que la page web interroge.

Les noeuds ecrivent :
  - des lignes "@EV {json}"  -> evenements structures (vols, portes, bilans)
  - le reste (texte)         -> console brute
Rien n'est calcule ici : le backend ne fait que lancer, lire et transmettre.
"""
import atexit
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import threading
import time

import config

IS_WIN = os.name == "nt"
EXE = ".exe" if IS_WIN else ""
NODE_FILES = ("node_a_vols", "node_c_sched", "node_d_passagers")
MAX_LOGS = 4000


def exe_path(name):
    return os.path.join(config.NODES_DIR, name + EXE)


# ------------------------------------------------------------------ etat de l'installation
def find_gcc():
    g = shutil.which("gcc")
    if g:
        return g
    for p in (r"C:\msys64\ucrt64\bin\gcc.exe", r"C:\msys64\mingw64\bin\gcc.exe",
              r"C:\msys64\clang64\bin\gcc.exe", r"C:\msys32\mingw32\bin\gcc.exe"):
        if os.path.exists(p):
            return p
    return None


def install_status():
    missing = [n for n in NODE_FILES if not os.path.exists(exe_path(n))]
    deps = {m: importlib.util.find_spec(m) is not None for m in ("numpy", "joblib", "sklearn")}
    gcc = find_gcc()
    return {
        "built": not missing,
        "missing": missing,
        "model": os.path.exists(config.MODEL_PATH),
        "deps": deps,
        "deps_ok": all(deps.values()),
        "gcc": gcc,
        "python": sys.version.split()[0],
        "platform": sys.platform,
    }


def build():
    """Compile les 3 noeuds C (meme commandes que build.sh). Retourne (ok, sortie)."""
    gcc = find_gcc()
    if not gcc:
        return False, ("gcc introuvable. Ouvrez un terminal MSYS2 UCRT64 et lancez : bash build.sh\n"
                       "(ou ajoutez C:\\msys64\\ucrt64\\bin au PATH).")
    out = []
    ok = True
    for n in NODE_FILES:
        src, dst = n + ".c", n + EXE
        if IS_WIN:
            variantes = [[gcc, "-O2", "-Wall", src, "-o", dst, "-static", "-lws2_32", "-lpthread"],
                         [gcc, "-O2", "-Wall", src, "-o", dst, "-lws2_32", "-lpthread"]]
        else:
            variantes = [[gcc, "-O2", "-Wall", src, "-o", dst, "-lpthread"]]
        done = False
        for cmd in variantes:
            p = subprocess.run(cmd, cwd=config.NODES_DIR, capture_output=True, text=True, errors="replace")
            out.append("$ " + " ".join(os.path.basename(x) if i == 0 else x for i, x in enumerate(cmd)))
            out.append((p.stdout + p.stderr).strip())
            if p.returncode == 0:
                done = True
                break
        if not done:
            ok = False
            break
    out.append("Compilation OK" if ok else "Compilation ECHOUEE")
    return ok, "\n".join(x for x in out if x)


# ------------------------------------------------------------------ job
class Job:
    def __init__(self, job_id, kind):
        self.id = job_id
        self.kind = kind                    # "run" | "compare"
        self.events = []
        self.lock = threading.Lock()
        self.status = "starting"            # starting | running | done | error | stopped
        self.stop = threading.Event()
        self.procs = {}
        self.nlogs = 0
        self.t_start = time.time()

    def add(self, ev):
        with self.lock:
            self.events.append(ev)

    def get(self, since):
        with self.lock:
            return self.events[since:since + 2500], min(len(self.events), since + 2500)


def _kill(p):
    if p is None or p.poll() is not None:
        return
    try:
        p.kill()
    except OSError:
        pass


def _reader(job, node, proc, tag, forward):
    for raw in iter(proc.stdout.readline, b""):
        line = raw.decode("utf-8", "replace").rstrip("\r\n")
        if not line:
            continue
        if line.startswith("@EV "):
            try:
                ev = json.loads(line[4:])
            except ValueError:
                continue
            ev.setdefault("node", node)
            if tag:
                ev.update(tag)
            if forward is None or forward(ev):
                job.add(ev)
        elif forward is None:
            job.nlogs += 1
            if job.nlogs <= MAX_LOGS:
                job.add({"ev": "log", "node": node, "line": line})


def _child_env():
    env = dict(os.environ)
    env["PYTHONIOENCODING"] = "utf-8"
    g = find_gcc()
    if g and IS_WIN:                              # DLL de MSYS2 si la liaison n'est pas statique
        env["PATH"] = os.path.dirname(g) + os.pathsep + env.get("PATH", "")
    return env


def _spawn(cmd, env):
    kw = dict(cwd=config.NODES_DIR, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
              stdin=subprocess.DEVNULL, env=env)
    if IS_WIN:
        kw["creationflags"] = subprocess.CREATE_NO_WINDOW
    return subprocess.Popen(cmd, **kw)


def execute(job, cfg, tag=None, forward=None):
    """Lance une experience complete (C, B, D puis A). Retourne True si A s'est bien termine."""
    args = config.node_args(cfg)
    env = _child_env()
    cmds = {
        "C": [exe_path("node_c_sched")] + args["C"],
        "B": [sys.executable, "-u", "node_b_ia.py"] + args["B"],
        "D": [exe_path("node_d_passagers")] + args["D"],
    }
    procs, readers = {}, []
    ok = False
    try:
        for k in ("C", "B", "D"):
            procs[k] = _spawn(cmds[k], env)
        job.procs = procs
        time.sleep(0.4)
        procs["A"] = _spawn([exe_path("node_a_vols")] + args["A"], env)
        for k, p in procs.items():
            t = threading.Thread(target=_reader, args=(job, k, p, tag, forward), daemon=True)
            t.start()
            readers.append(t)
        n = cfg["n"] if cfg["mode"] != "scenario" else 1
        limite = 40 + 0.25 * n
        t0 = time.time()
        while procs["A"].poll() is None:
            if job.stop.is_set() or time.time() - t0 > limite:
                break
            time.sleep(0.05)
        if procs["A"].poll() is None:
            _kill(procs["A"])
            if not job.stop.is_set():
                job.add({"ev": "error", "msg": "Le noeud A ne s'est pas termine a temps."})
        else:
            ok = procs["A"].returncode == 0
        t1 = time.time()
        for k in ("C", "B", "D"):                 # C, B, D se terminent seuls (FIN_TEST)
            while procs[k].poll() is None and time.time() - t1 < 8 and not job.stop.is_set():
                time.sleep(0.05)
    finally:
        for p in procs.values():
            _kill(p)
        for p in procs.values():
            try:
                p.wait(timeout=3)
            except Exception:
                pass
        for t in readers:
            t.join(timeout=2)
    return ok


class Runner:
    def __init__(self):
        self.job = None
        self.counter = 0
        self.lock = threading.Lock()
        atexit.register(self.stop)

    def stop(self):
        with self.lock:
            j = self.job
        if j and j.status in ("starting", "running"):
            j.stop.set()
            for p in list(j.procs.values()):
                _kill(p)
            for _ in range(60):
                if j.status not in ("starting", "running"):
                    break
                time.sleep(0.05)

    def _new(self, kind):
        self.stop()
        with self.lock:
            self.counter += 1
            self.job = Job(self.counter, kind)
            return self.job

    # ---- une simulation (avec animation) ----
    def start_run(self, cfg):
        job = self._new("run")
        threading.Thread(target=self._run, args=(job, cfg), daemon=True).start()
        return job

    def _run(self, job, cfg):
        job.add({"ev": "status", "state": "starting", "msg": "Demarrage des 4 noeuds (A, B, C, D)..."})
        job.add({"ev": "config", "cfg": cfg})
        job.status = "running"
        try:
            ok = execute(job, cfg)
        except Exception as e:                    # noqa: BLE001
            job.add({"ev": "error", "msg": "Erreur au lancement : %s" % e})
            ok = False
        got_end = any(e.get("ev") == "run_end" for e in job.events)
        if job.stop.is_set():
            job.status = "stopped"
        elif ok and got_end:
            job.status = "done"
        else:
            job.status = "error"
            if not any(e.get("ev") == "error" for e in job.events):
                job.add({"ev": "error", "msg": "La simulation s'est terminee sans resultat (voir la console)."})
        job.add({"ev": "status", "state": job.status})

    # ---- comparaison de politiques ----
    def start_compare(self, cfg, policies, reps):
        job = self._new("compare")
        threading.Thread(target=self._compare, args=(job, cfg, policies, reps), daemon=True).start()
        return job

    def _compare(self, job, cfg, policies, reps):
        job.status = "running"
        total = len(policies) * reps
        job.add({"ev": "status", "state": "starting", "msg": "Comparaison de %d politique(s) x %d" % (len(policies), reps)})
        job.add({"ev": "config", "cfg": cfg, "policies": policies, "reps": reps, "total": total})
        k = 0
        for rep in range(reps):
            for pol in policies:
                if job.stop.is_set():
                    break
                k += 1
                c = dict(cfg)
                c["policy"] = pol
                c["proof"] = 0
                if rep:                              # repetitions : memes vols (meme graine)
                    pass
                job.add({"ev": "cmp_progress", "k": k, "total": total, "policy": pol, "rep": rep})
                keep = []
                execute(job, c, tag={"policy": pol, "rep": rep},
                        forward=lambda ev, keep=keep: (keep.append(ev) or False))
                end = next((e for e in keep if e.get("ev") == "run_end"), None)
                nodes = {e["node"]: e for e in keep if e.get("ev") == "node_end"}
                job.add({"ev": "cmp_result", "policy": pol, "rep": rep, "stats": end, "nodes": nodes})
                time.sleep(0.3)
        job.status = "stopped" if job.stop.is_set() else "done"
        job.add({"ev": "status", "state": job.status})
