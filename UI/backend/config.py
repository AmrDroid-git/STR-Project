"""
config.py - Reglages de la simulation : valeurs par defaut, limites et
traduction en arguments de ligne de commande pour les 4 noeuds.

Une seule source de verite : la page web lit DEFAULTS / LIMITS via /api/info
et le serveur re-verifie (et borne) tout ce qu'il recoit.
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
NODES_DIR = os.path.join(ROOT, "nodes")
MODEL_PATH = os.path.join(NODES_DIR, "modele_correspondance.joblib")

POLICIES = ["ia", "edf", "dm", "rm", "fifo"]
MODES = ["scenario", "normal", "surcharge"]

# cle : (type, defaut, minimum, maximum)
SPEC = {
    # --- scenario TU701 ---
    "retard":       (int, 25, 1, 55),        # retard du vol (min)
    "file":         (int, 150, 0, 600),      # file de securite (personnes)
    "corr":         (int, 35, 1, 200),       # passagers en correspondance
    "pax":          (int, 240, 1, 600),      # passagers du vol
    "marge":        (int, 59, 10, 240),      # minutes avant la correspondance (avant retard)
    "deplac":       (int, 8, 1, 60),         # deplacement jusqu'a la porte prevue (min)
    "deplac_repli": (int, 16, 1, 60),        # deplacement jusqu'a la porte de repli (min)
    "panne":        (int, 1, 0, 1),          # 1 = la porte G12 tombe en panne a 10h06
    "scn_gates":    (int, 3, 2, 12),         # nombre de portes du scenario
    "proof":        (int, 1, 0, 1),          # preuve de concurrence (200 essais)
    # --- charge (normal / surcharge) ---
    "n":            (int, 150, 1, 450),      # nombre de vols
    "ecart":        (float, -1.0, -1.0, 1000.0),  # espacement entre vols (ms) ; -1 = defaut du mode
    "inj":          (int, 4, 1, 8),          # threads injecteurs (surcharge)
    "pannes":       (int, 12, 0, 30),        # pannes de portes pendant la rafale
    "gates":        (int, 0, 0, 512),        # nombre de portes ; 0 = automatique (assez pour tous les vols)
    "hs_init":      (int, -1, -1, 20),       # portes HS au depart ; -1 = defaut du mode
    "seed":         (int, 0, 0, 2000000000), # graine des vols aleatoires ; 0 = graine d'origine
    "retard_min":   (int, 5, 1, 55),
    "retard_max":   (int, 30, 1, 55),
    "corr_min":     (int, 10, 1, 200),
    "corr_max":     (int, 40, 1, 200),
    "file_min":     (int, 60, 0, 600),
    "file_max":     (int, 180, 0, 600),
    # --- systeme ---
    "workers":      (int, 3, 1, 8),          # threads W (noeud A) qui allouent les portes
    "agents":       (int, 3, 1, 8),          # threads agents (noeud D)
    "bus":          (int, 2, 1, 16),         # bus (semaphore compteur du noeud D)
    "window":       (int, 4, 1, 32),         # vols traites en meme temps par C
    "svc_porte":    (float, 1.0, 0.0, 50.0), # duree de la recherche de porte (ms)
    "svc_decision": (float, 0.2, 0.0, 50.0), # duree de la decision de C (ms)
    "svc_pax":      (float, 2.0, 0.0, 100.0),# duree trajet bus + prise en charge (ms)
    "min_ms":       (float, 20.0, 1.0, 1000.0),  # ms reelles par minute logique
    "formule":      (int, 0, 0, 1),          # 1 = IA par formule (sans joblib)
}
LISTS = {                                    # cle : (defaut, minimum, maximum)
    "dl":      ([50.0, 100.0, 200.0], 1.0, 10000.0),   # echeances URGENT / WARNING / NORMAL (ms)
    "thr":     ([0.70, 0.40], 0.0, 1.0),               # seuils de risque URGENT / WARNING
    "periods": ([200.0, 150.0, 250.0], 1.0, 10000.0),  # periodes des classes (pour RM)
}

DEFAULTS = {"mode": "scenario", "policy": "ia"}
DEFAULTS.update({k: v[1] for k, v in SPEC.items()})
DEFAULTS.update({k: list(v[0]) for k, v in LISTS.items()})
LIMITS = {k: [v[2], v[3]] for k, v in SPEC.items()}
LIMITS.update({k: [v[1], v[2]] for k, v in LISTS.items()})


def _clamp(v, lo, hi):
    return lo if v < lo else (hi if v > hi else v)


def clean(raw):
    """Reglages recus de la page -> reglages complets, valides et bornes."""
    raw = raw if isinstance(raw, dict) else {}
    cfg = dict(DEFAULTS)
    mode = raw.get("mode", cfg["mode"])
    cfg["mode"] = mode if mode in MODES else "scenario"
    pol = raw.get("policy", cfg["policy"])
    cfg["policy"] = pol if pol in POLICIES else "ia"
    for k, (typ, dflt, lo, hi) in SPEC.items():
        try:
            v = typ(float(raw[k])) if k in raw else dflt
        except (TypeError, ValueError):
            v = dflt
        cfg[k] = _clamp(v, lo, hi)
    for k, (dflt, lo, hi) in LISTS.items():
        v = raw.get(k)
        try:
            v = [float(x) for x in v]
        except (TypeError, ValueError):
            v = None
        if not v or len(v) != len(dflt):
            v = list(dflt)
        cfg[k] = [_clamp(x, lo, hi) for x in v]
    # coherences : plages min <= max, seuil URGENT >= seuil WARNING
    for a in ("retard", "corr", "file"):
        if cfg[a + "_min"] > cfg[a + "_max"]:
            cfg[a + "_min"], cfg[a + "_max"] = cfg[a + "_max"], cfg[a + "_min"]
    if cfg["thr"][0] < cfg["thr"][1]:
        cfg["thr"] = [cfg["thr"][1], cfg["thr"][0]]
    return cfg


def _csv(values, fmt="%g"):
    return ",".join(fmt % x for x in values)


def node_args(cfg):
    """Arguments de ligne de commande de chaque noeud (A, B, C, D)."""
    common_a_c = ["--dl", _csv(cfg["dl"]), "--thr", _csv(cfg["thr"]), "--min-ms", "%g" % cfg["min_ms"]]

    a = [cfg["mode"], "--json", "--workers", str(cfg["workers"]),
         "--service-ms", "%g" % cfg["svc_porte"]] + common_a_c
    if cfg["mode"] == "scenario":
        a += ["--retard", str(cfg["retard"]), "--file", str(cfg["file"]), "--corr", str(cfg["corr"]),
              "--pax", str(cfg["pax"]), "--marge", str(cfg["marge"]), "--deplac", str(cfg["deplac"]),
              "--deplac-repli", str(cfg["deplac_repli"]), "--panne", str(cfg["panne"]),
              "--scn-gates", str(cfg["scn_gates"]), "--proof", str(cfg["proof"])]
    else:
        a += ["--n", str(cfg["n"]), "--inj", str(cfg["inj"]), "--pannes", str(cfg["pannes"]),
              "--hs-init", str(cfg["hs_init"]), "--gates", str(cfg["gates"]), "--seed", str(cfg["seed"]),
              "--retard-min", str(cfg["retard_min"]), "--retard-max", str(cfg["retard_max"]),
              "--corr-min", str(cfg["corr_min"]), "--corr-max", str(cfg["corr_max"]),
              "--file-min", str(cfg["file_min"]), "--file-max", str(cfg["file_max"])]
        if cfg["ecart"] >= 0:
            a += ["--ecart", "%g" % cfg["ecart"]]

    c = [cfg["policy"], "--json", "--window", str(cfg["window"]),
         "--service-ms", "%g" % cfg["svc_decision"], "--periods", _csv(cfg["periods"])] + common_a_c
    d = ["--json", "--agents", str(cfg["agents"]), "--bus", str(cfg["bus"]),
         "--service-ms", "%g" % cfg["svc_pax"]]
    b = ["--json", "--thr", _csv(cfg["thr"])]
    b += ["--formule"] if cfg["formule"] else ["--modele", MODEL_PATH]
    return {"A": a, "B": b, "C": c, "D": d}
