#!/usr/bin/env python3
"""
bench.py - Campagne automatique de mesures du systeme AI Smart Airport

Lance les 4 noeuds (C, B, D puis A) pour chaque experience, recupere la sortie
du noeud A, en extrait les mesures et ecrit dans results/bench_<date>/ :
    runs.csv       une ligne par execution (toutes les mesures)
    summary.csv    moyennes / min / max par experience
    RESULTATS.md   tableaux prets a coller dans le rapport
    raw/           sorties brutes des 4 noeuds
    *.png          graphiques (si matplotlib est installe)

Experiences (plan standard) :
  1. scenario 25 150      temps de reaction du cas du professeur     (x REPS)
  2. normal 20            charge fluide                              (x REPS)
  3. surcharge 150        politiques ia / edf / fifo                 (x REPS)
  4. surcharge N          montee en charge N = 25, 50, 100, 150, 300 (x REPS_SCAL)

Utilisation (depuis le dossier projet_final, noeuds deja compiles) :
  python bench.py                 # plan standard (environ 4 minutes)
  python bench.py --quick         # version rapide (2 repetitions, environ 1,5 min)
  python bench.py --reps 8        # plus de repetitions
  python bench.py --modele chemin\\modele_correspondance.joblib

Ne modifie aucun code des noeuds : le noeud A est lance avec les memes
commandes qu'a la main et son tableau est lu.
"""
import argparse
import csv
import datetime
import os
import re
import statistics
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SYS_DIR = os.path.join(HERE, "system")
EXE = ".exe" if os.name == "nt" else ""
NUM = re.compile(r"-?\d+(?:\.\d+)?")


# ---------------------------------------------------------------- lancement
def trouver_modele(arg):
    if arg:
        return os.path.abspath(arg)
    for d in (SYS_DIR, os.path.join(HERE, "ai")):
        p = os.path.join(d, "modele_correspondance.joblib")
        if os.path.exists(p):
            return p
    return None


def exe(nom):
    return os.path.join(SYS_DIR, nom + EXE)


def lancer(politique, args_a, modele, raw_prefix, timeout=180):
    """Lance C, B, D puis A. Retourne (sortie_A, sortie_C, ok)."""
    fichiers = {}
    procs = {}
    for k in ("C", "B", "D"):
        fichiers[k] = open(raw_prefix + "_" + k + ".txt", "w")
    try:
        procs["C"] = subprocess.Popen([exe("node_c_sched"), politique], cwd=SYS_DIR,
                                      stdout=fichiers["C"], stderr=subprocess.STDOUT)
        procs["B"] = subprocess.Popen([sys.executable, "node_b_ia.py", "--modele", modele], cwd=SYS_DIR,
                                      stdout=fichiers["B"], stderr=subprocess.STDOUT)
        procs["D"] = subprocess.Popen([exe("node_d_passagers")], cwd=SYS_DIR,
                                      stdout=fichiers["D"], stderr=subprocess.STDOUT)
        time.sleep(0.4)
        a = subprocess.Popen([exe("node_a_vols")] + args_a, cwd=SYS_DIR,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             universal_newlines=True, errors="replace")
        ok = True
        try:
            sortie_a = a.communicate(timeout=timeout)[0]
        except subprocess.TimeoutExpired:
            a.kill()
            sortie_a = a.communicate()[0]
            ok = False
        for k, p in procs.items():            # C, B, D se terminent seuls (FIN_TEST)
            try:
                p.wait(timeout=15)
            except subprocess.TimeoutExpired:
                p.kill()
                ok = False
    finally:
        for p in procs.values():
            if p.poll() is None:
                p.kill()
        for f in fichiers.values():
            f.close()
    with open(raw_prefix + "_A.txt", "w") as f:
        f.write(sortie_a)
    with open(raw_prefix + "_C.txt") as f:
        sortie_c = f.read()
    return sortie_a, sortie_c, ok


# ---------------------------------------------------------------- analyse
def nums(cell):
    return [float(x) for x in NUM.findall(cell)]


# etiquette (debut de ligne) -> liste de noms de mesures dans l'ordre des nombres de la cellule
LIGNES = [
    ("Vols / messages", ["vols", "msgs"]),
    ("Portes HS", ["hs_init", "hs_dyn"]),
    ("Duree totale", ["duree_ms"]),
    ("Debit", ["debit_vols_s"]),
    ("Evenement -> decision", ["e2e_moy", "e2e_p95", "e2e_max"]),
    ("URGENT moy", ["urg_moy", "urg_max", "urg_n"]),
    ("WARNING moy", ["warn_moy", "warn_max", "warn_n"]),
    ("NORMAL moy", ["norm_moy", "norm_max", "norm_n"]),
    ("Echeances URGENT", ["urg_tenues", "urg_total"]),
    ("Echeances WARNING", ["warn_tenues", "warn_total"]),
    ("Echeances NORMAL", ["norm_tenues", "norm_total"]),
    ("Mutex portes", ["mutex_acq", "mutex_cont"]),
    ("Semaphore portes", ["sem_refus"]),
    ("Semaphore bus", ["bus_attentes", "bus_attente_moy"]),
    ("Attente dans la file", ["fileA_moy", "fileA_max"]),
    ("Latence A>B", ["lat_ab_moy", "lat_ab_max"]),
    ("Latence C>D", ["lat_cd_moy", "lat_cd_max"]),
    ("Inference IA", ["inf_moy", "inf_max"]),
    ("Messages perdus", ["perdus"]),
    ("Portes attribuees deux fois", ["doubles"]),
    ("Incoherences de porte", ["incoh"]),
]


def parse_tableau(texte):
    """Retourne {nom_colonne: {mesure: valeur}} depuis le tableau comparatif de A."""
    res = {}
    lignes = texte.splitlines()
    debut = None
    for i, l in enumerate(lignes):
        if l.startswith("TABLEAU COMPARATIF"):
            debut = i
            break
    if debut is None:
        return res
    colonnes = None
    for l in lignes[debut + 1:]:
        if "|" not in l:
            continue
        cells = [c.strip() for c in l.split("|")]
        if cells[0].startswith("Critere"):
            colonnes = cells[1:]
            for c in colonnes:
                res[c] = {}
            continue
        if colonnes is None or cells[0].startswith("-"):
            continue
        for prefixe, noms in LIGNES:
            if cells[0].startswith(prefixe):
                for j, col in enumerate(colonnes):
                    if j + 1 >= len(cells):
                        continue
                    v = nums(cells[j + 1])
                    for k, nom in enumerate(noms):
                        if k < len(v):
                            res[col][nom] = v[k]
                break
        if cells[0].startswith("Invariant"):
            for j, col in enumerate(colonnes):
                if j + 1 < len(cells):
                    res[col]["invariant_ok"] = 1.0 if cells[j + 1].startswith("OK") else 0.0
    return res


def parse_scenario(texte):
    m = {}
    r = re.search(r"SANS synchronisation\s*:\s*(\d+) .*? sur (\d+) essais", texte)
    if r:
        m["sync_sans"], m["sync_essais"] = float(r.group(1)), float(r.group(2))
    r = re.search(r"AVEC semaphore \+ mutex\s*:\s*(\d+) ", texte)
    if r:
        m["sync_avec"] = float(r.group(1))
    r = re.search(r"risque de correspondance manquee ([\d.]+) %", texte)
    if r:
        m["risque_pct"] = float(r.group(1))
    r = re.search(r"Porte choisie : (\S+)", texte)
    if r:
        m["porte"] = r.group(1)
    r = re.search(r"Evenement initial \(10h05\) -> decision finale : ([\d.]+) ms", texte)
    if r:
        m["total_ms"] = float(r.group(1))
    r = re.search(r"REACTION du systeme .*?: ([\d.]+) ms", texte)
    if r:
        m["reaction_ms"] = float(r.group(1))
    r = re.search(r"Echeance \w+ : ([\d.]+) ms -> (\w+)", texte)
    if r:
        m["echeance_ms"] = float(r.group(1))
        m["echeance_ok"] = 1.0 if r.group(2) == "RESPECTEE" else 0.0
    if "COHERENT" in texte and "INCOHERENT" not in texte:
        m["coherent"] = 1.0
    return m


# ---------------------------------------------------------------- statistiques
def stat(vals):
    vals = [v for v in vals if v is not None]
    if not vals:
        return (0.0, 0.0, 0.0)
    return (statistics.mean(vals), min(vals), max(vals))


def f(x, d=2):
    return ("%." + str(d) + "f") % x


def pct(a, b):
    return 100.0 * a / b if b else 0.0


# ---------------------------------------------------------------- campagne
def main():
    ap = argparse.ArgumentParser(description="Campagne de mesures AI Smart Airport")
    ap.add_argument("--reps", type=int, default=5, help="repetitions (defaut 5)")
    ap.add_argument("--reps-scal", type=int, default=3, help="repetitions de la montee en charge (defaut 3)")
    ap.add_argument("--quick", action="store_true", help="2 repetitions partout")
    ap.add_argument("--modele", help="chemin du modele .joblib")
    ap.add_argument("--pause", type=float, default=1.2, help="pause entre 2 executions (s)")
    args = ap.parse_args()
    reps = 2 if args.quick else args.reps
    reps_scal = 2 if args.quick else args.reps_scal

    modele = trouver_modele(args.modele)
    if not modele or not os.path.exists(modele):
        sys.exit("ERREUR : modele_correspondance.joblib introuvable (le copier dans system\\ ou ai\\, ou --modele).")
    for n in ("node_a_vols", "node_c_sched", "node_d_passagers"):
        if not os.path.exists(exe(n)):
            sys.exit("ERREUR : %s introuvable : compiler d abord (bash build_all.sh)." % exe(n))

    stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    out = os.path.join(HERE, "results", "bench_" + stamp)
    raw = os.path.join(out, "raw")
    os.makedirs(raw)

    plan = []
    plan += [("scenario", "ia", ["scenario", "25", "150"], "scenario_25_150", {})] * reps
    plan += [("normal", "ia", ["normal", "20"], "normal_20", {})] * reps
    for pol in ("ia", "edf", "fifo"):
        plan += [("politique", pol, ["surcharge", "150"], "surcharge_150_" + pol, {})] * reps
    for n in (25, 50, 100, 150, 300):
        plan += [("echelle", "ia", ["surcharge", str(n)], "surcharge_%d_ia" % n, {"N": n})] * reps_scal

    print("Campagne : %d executions (modele : %s)" % (len(plan), modele))
    print("Sortie  : %s\n" % out)
    lignes = []        # une ligne par execution
    compteur = {}
    t_debut = time.time()
    for i, (exp, pol, a_args, nom, extra) in enumerate(plan):
        compteur[nom] = compteur.get(nom, 0) + 1
        prefixe = os.path.join(raw, "%s_%d" % (nom, compteur[nom]))
        print("[%2d/%d] %-8s politique=%-4s %-22s" % (i + 1, len(plan), exp, pol, " ".join(a_args)), end=" ", flush=True)
        sa, sc, ok = lancer(pol, a_args, modele, prefixe)
        ligne = {"experience": exp, "nom": nom, "politique": pol, "commande": " ".join(a_args), "run": compteur[nom], "ok": int(ok)}
        ligne.update(extra)
        if a_args[0] == "scenario":
            ligne.update(parse_scenario(sa))
            print("-> reaction %s ms" % ligne.get("reaction_ms", "?"))
        else:
            tab = parse_tableau(sa)
            col = a_args[0].upper()
            col = "NORMAL" if col == "NORMAL" else "SURCHARGE"
            ligne.update(tab.get(col, {}))
            print("-> %s vols, %s ms, URGENT tenues %s/%s" % (
                int(ligne.get("vols", 0)), ligne.get("duree_ms", "?"),
                int(ligne.get("urg_tenues", 0)), int(ligne.get("urg_total", 0))))
        lignes.append(ligne)
        time.sleep(args.pause)

    # ---- runs.csv
    cles = []
    for l in lignes:
        for k in l:
            if k not in cles:
                cles.append(k)
    with open(os.path.join(out, "runs.csv"), "w", newline="") as fcsv:
        w = csv.DictWriter(fcsv, fieldnames=cles)
        w.writeheader()
        w.writerows(lignes)

    # ---- agregation
    def groupe(nom):
        return [l for l in lignes if l["nom"] == nom]

    def moy(g, cle):
        return stat([l.get(cle) for l in g if cle in l])[0]

    def mx(g, cle):
        return stat([l.get(cle) for l in g if cle in l])[2]

    md = []
    md.append("# Resultats de la campagne de mesures")
    md.append("")
    md.append("Date : %s - %d executions en %.0f s - modele : `%s`  " % (
        datetime.datetime.now().strftime("%Y-%m-%d %H:%M"), len(lignes), time.time() - t_debut, os.path.basename(modele)))
    md.append("Machine : %s, %s coeurs logiques, Python %s  " % (
        os.environ.get("PROCESSOR_IDENTIFIER", os.name), os.cpu_count(), sys.version.split()[0]))
    md.append("")

    # 1. scenario
    g = groupe("scenario_25_150")
    md.append("## 1. Scenario du professeur (retard 25 min, G12 HS, file 150) - %d executions" % len(g))
    md.append("")
    md.append("| Mesure | Moyenne | Minimum | Maximum |")
    md.append("| --- | --- | --- | --- |")
    for lab, cle, d in (("Reaction apres le dernier evenement 10h08 (ms)", "reaction_ms", 3),
                        ("Evenement initial 10h05 -> decision (ms)", "total_ms", 3)):
        a, b, c = stat([l.get(cle) for l in g])
        md.append("| %s | %s | %s | %s |" % (lab, f(a, d), f(b, d), f(c, d)))
    ok_e = sum(1 for l in g if l.get("echeance_ok") == 1.0)
    md.append("")
    md.append("Risque estime : %s %% ; porte choisie : %s ; echeance de 50 ms respectee dans %d executions sur %d ; "
              "preuve de concurrence : %s conflits sur %s sans synchronisation (moyenne), %s avec." % (
                  f(moy(g, "risque_pct"), 1), g[0].get("porte", "?") if g else "?", ok_e, len(g),
                  f(moy(g, "sync_sans"), 0), f(moy(g, "sync_essais"), 0), f(mx(g, "sync_avec"), 0)))
    md.append("")

    # 2. normal vs surcharge
    gn, gs = groupe("normal_20"), groupe("surcharge_150_ia")
    md.append("## 2. Charge normale contre surcharge (politique ia) - moyenne de %d executions" % len(gn))
    md.append("")
    md.append("| Critere | Normal (20 vols) | Surcharge (150 vols) |")
    md.append("| --- | --- | --- |")
    rows = [
        ("Duree totale (ms)", "duree_ms", 1), ("Debit (vols/s)", "debit_vols_s", 0),
        ("Evenement -> decision moyen (ms)", "e2e_moy", 2), ("Evenement -> decision p95 (ms)", "e2e_p95", 2),
        ("Evenement -> decision max (ms)", "e2e_max", 2),
        ("URGENT moyen (ms)", "urg_moy", 2), ("WARNING moyen (ms)", "warn_moy", 2), ("NORMAL moyen (ms)", "norm_moy", 2),
        ("Mutex des portes : contentions", "mutex_cont", 1), ("Semaphore des bus : attentes", "bus_attentes", 1),
        ("Latence A>B moyenne (ms)", "lat_ab_moy", 2), ("Latence C>D moyenne (ms)", "lat_cd_moy", 2),
        ("Inference IA moyenne (ms)", "inf_moy", 3),
    ]
    for lab, cle, d in rows:
        md.append("| %s | %s | %s |" % (lab, f(moy(gn, cle), d), f(moy(gs, cle), d)))
    for lab, a, b in (("URGENT", "urg_tenues", "urg_total"), ("WARNING", "warn_tenues", "warn_total"), ("NORMAL", "norm_tenues", "norm_total")):
        md.append("| Echeances %s tenues (%%) | %s | %s |" % (
            lab, f(pct(sum(l.get(a, 0) for l in gn), sum(l.get(b, 0) for l in gn)), 1),
            f(pct(sum(l.get(a, 0) for l in gs), sum(l.get(b, 0) for l in gs)), 1)))
    md.append("")

    # 3. politiques
    md.append("## 3. Comparaison des politiques (surcharge, 150 vols) - moyenne de %d executions" % reps)
    md.append("")
    md.append("| Mesure | ia | edf | fifo |")
    md.append("| --- | --- | --- | --- |")
    gp = {p: groupe("surcharge_150_" + p) for p in ("ia", "edf", "fifo")}
    for lab, cle, d in (("Debit (vols/s)", "debit_vols_s", 0), ("URGENT : reponse moyenne (ms)", "urg_moy", 2),
                        ("URGENT : reponse maximale (ms)", "urg_max", 2), ("WARNING : reponse moyenne (ms)", "warn_moy", 2),
                        ("NORMAL : reponse moyenne (ms)", "norm_moy", 2)):
        md.append("| %s | %s | %s | %s |" % (lab, *[f(moy(gp[p], cle), d) for p in ("ia", "edf", "fifo")]))
    for lab, a, b in (("URGENT", "urg_tenues", "urg_total"), ("WARNING", "warn_tenues", "warn_total"), ("NORMAL", "norm_tenues", "norm_total")):
        md.append("| Echeances %s tenues (%%) | %s | %s | %s |" % (
            lab, *[f(pct(sum(l.get(a, 0) for l in gp[p]), sum(l.get(b, 0) for l in gp[p])), 1) for p in ("ia", "edf", "fifo")]))
    md.append("")

    # 4. montee en charge
    md.append("## 4. Montee en charge : que se passe-t-il quand le nombre d'evenements double ? (politique ia)")
    md.append("")
    md.append("| Vols | Duree (ms) | Debit (vols/s) | Attente moy (ms) | p95 (ms) | URGENT moy (ms) | URGENT tenues (%) | NORMAL tenues (%) | Attentes bus |")
    md.append("| --- | --- | --- | --- | --- | --- | --- | --- | --- |")
    echelle = []
    for n in (25, 50, 100, 150, 300):
        g = groupe("surcharge_%d_ia" % n)
        if not g:
            continue
        ut = pct(sum(l.get("urg_tenues", 0) for l in g), sum(l.get("urg_total", 0) for l in g))
        nt = pct(sum(l.get("norm_tenues", 0) for l in g), sum(l.get("norm_total", 0) for l in g))
        echelle.append((n, moy(g, "duree_ms"), moy(g, "debit_vols_s"), moy(g, "e2e_moy"), moy(g, "e2e_p95"), moy(g, "urg_moy"), ut, nt, moy(g, "bus_attentes")))
        md.append("| %d | %s | %s | %s | %s | %s | %s | %s | %s |" % (
            n, f(echelle[-1][1], 1), f(echelle[-1][2], 0), f(echelle[-1][3], 2), f(echelle[-1][4], 2),
            f(echelle[-1][5], 2), f(ut, 1), f(nt, 1), f(echelle[-1][8], 0)))
    if len(echelle) >= 2:
        d = {e[0]: e for e in echelle}
        if 150 in d and 300 in d:
            md.append("")
            md.append("Passage de 150 a 300 vols : duree x%s, attente moyenne x%s, debit x%s." % (
                f(d[300][1] / d[150][1], 2) if d[150][1] else "?", f(d[300][3] / d[150][3], 2) if d[150][3] else "?",
                f(d[300][2] / d[150][2], 2) if d[150][2] else "?"))
    md.append("")

    # 5. integrite
    perdus = sum(l.get("perdus", 0) for l in lignes)
    doubles = sum(l.get("doubles", 0) for l in lignes)
    incoh = sum(l.get("incoh", 0) for l in lignes)
    inv = sum(1 for l in lignes if l.get("invariant_ok") == 0.0)
    ko = sum(1 for l in lignes if not l.get("ok", 1))
    md.append("## 5. Controles d'integrite sur toute la campagne (%d executions)" % len(lignes))
    md.append("")
    md.append("| Controle | Resultat |")
    md.append("| --- | --- |")
    md.append("| Messages perdus (decisions manquantes) | %d |" % perdus)
    md.append("| Portes attribuees deux fois | %d |" % doubles)
    md.append("| Incoherences de porte | %d |" % incoh)
    md.append("| Executions avec invariant semaphore = portes libres viole | %d |" % inv)
    md.append("| Executions interrompues ou en erreur | %d |" % ko)
    md.append("")
    with open(os.path.join(out, "RESULTATS.md"), "w", encoding="utf-8") as fm:
        fm.write("\n".join(md))

    # ---- summary.csv
    with open(os.path.join(out, "summary.csv"), "w", newline="") as fs:
        w = csv.writer(fs)
        w.writerow(["nom", "mesure", "moyenne", "min", "max", "n"])
        noms = []
        for l in lignes:
            if l["nom"] not in noms:
                noms.append(l["nom"])
        for nom in noms:
            g = groupe(nom)
            for cle in cles:
                if cle in ("experience", "nom", "politique", "commande", "run", "ok", "porte"):
                    continue
                vals = [l[cle] for l in g if cle in l and isinstance(l[cle], (int, float))]
                if vals:
                    w.writerow([nom, cle, "%.4f" % statistics.mean(vals), "%.4f" % min(vals), "%.4f" % max(vals), len(vals)])

    # ---- graphiques (optionnels)
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        if len(echelle) >= 2:
            fig, ax = plt.subplots(1, 2, figsize=(10, 4))
            ax[0].plot([e[0] for e in echelle], [e[1] for e in echelle], "o-")
            ax[0].set_xlabel("nombre de vols en rafale"); ax[0].set_ylabel("duree totale (ms)"); ax[0].set_title("Duree vs nombre d'evenements")
            ax[1].plot([e[0] for e in echelle], [e[6] for e in echelle], "o-", label="URGENT (50 ms)")
            ax[1].plot([e[0] for e in echelle], [e[7] for e in echelle], "s-", label="NORMAL (200 ms)")
            ax[1].set_xlabel("nombre de vols en rafale"); ax[1].set_ylabel("echeances tenues (%)"); ax[1].legend(); ax[1].set_title("Echeances tenues")
            fig.tight_layout(); fig.savefig(os.path.join(out, "montee_en_charge.png"), dpi=130); plt.close(fig)
        fig, ax = plt.subplots(figsize=(6, 4))
        pols = ("ia", "edf", "fifo")
        ax.bar(pols, [pct(sum(l.get("urg_tenues", 0) for l in gp[p]), sum(l.get("urg_total", 0) for l in gp[p])) for p in pols])
        ax.set_ylabel("echeances URGENT tenues (%)"); ax.set_title("Politiques en surcharge (150 vols)")
        fig.tight_layout(); fig.savefig(os.path.join(out, "politiques.png"), dpi=130); plt.close(fig)
        print("Graphiques ecrits (matplotlib).")
    except Exception as e:                       # matplotlib absent : pas grave
        print("(graphiques ignores : %s)" % e.__class__.__name__)

    print("\nTermine en %.0f s." % (time.time() - t_debut))
    print("Resultats : %s" % os.path.join(out, "RESULTATS.md"))
    print("Controle : %d perdus, %d doubles, %d incoherences." % (perdus, doubles, incoh))


if __name__ == "__main__":
    main()
