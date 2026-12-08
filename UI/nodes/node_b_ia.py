#!/usr/bin/env python3
"""
node_b_ia.py - Milestone 8 : Noeud B = Module IA (serveur persistant)

Role :
  1) charge modele_correspondance.joblib UNE SEULE FOIS au demarrage
  2) ecoute A (port 5002). Il tient un CONTEXTE par vol, mis a jour par :
        RETARD_VOL   : retard, passagers en correspondance, temps restant,
                       deplacement, securite
                       (eval=1 : charge, prediction immediate
                        eval=0 : scenario, on attend EVAL_RISQUE)
        PORTE_HS     : la porte prevue est tombee en panne
                       -> deplacement vers la porte de repli (deplac)
        FILE_PAX     : file de securite detectee -> attente securite (secu)
        EVAL_RISQUE  : 10h08, evaluation du risque avec TOUT le contexte
  3) predit le risque de correspondance manquee (temps d'inference mesure)
  4) envoie RISQUE_IA a C (port 5003)
  5) recoit la DECISION_FINALE de C et verifie la coherence

Utilisation :
  python node_b_ia.py                 # modele joblib (normal)
  python node_b_ia.py --formule       # sans joblib : memes poids en formule
  python node_b_ia.py --modele chemin/vers/modele.joblib
"""
import argparse
import math
import os
import select
import socket
import sys
import time

import warnings
warnings.filterwarnings("ignore", message="X does not have valid feature names")

HOST = "127.0.0.1"
PORT_B = 5002          # B ecoute ici (A se connecte)
PORT_C = 5003          # C = hub (B se connecte)

# Poids de la regression logistique (utilises seulement avec --formule)
POIDS = {"intercept": 1.9032, "retard": 0.0127, "nb_corr": 0.2752,
         "restant": -0.5139, "deplac": 0.5004, "secu": 0.5364}

NON_APPLICATIFS = ("HELLO", "FIN_TEST")


def now_ms():
    """Horloge monotone en ms (QueryPerformanceCounter sous Windows) :
    meme horloge que les noeuds C, donc les latences sont comparables."""
    return time.perf_counter() * 1000.0


SEUILS = [0.70, 0.40]     # (UI) seuils URGENT / WARNING, reglables avec --thr


def niveau_de(risque):
    if risque >= SEUILS[0]:
        return "URGENT"
    if risque >= SEUILS[1]:
        return "WARNING"
    return "NORMAL"


# ---------------------------------------------------------------- messages
_seq = 0
envoyes = 0
recus = 0
journal = []              # journal differe (affiche apres la decision)
_avert_horloge = False


def nouveau_message(type_, **champs):
    global _seq
    _seq += 1
    m = {"id": "B%d" % _seq, "type": type_, "from": "B", "ts": "0"}
    m.update(champs)
    return m


def envoyer(sock, m):
    """Horodate (ts) puis envoie le message. Retourne l'instant d'emission."""
    global envoyes
    t = now_ms()
    m["ts"] = "%.3f" % t
    ligne = ";".join("%s=%s" % (k, v) for k, v in m.items()) + "\n"
    sock.sendall(ligne.encode("ascii"))
    if m["type"] not in NON_APPLICATIFS:
        envoyes += 1
    return t


def latence(m, t_rx):
    global _avert_horloge
    lat = t_rx - float(m.get("ts", "0"))
    if lat < 0:
        if not _avert_horloge:
            print("[!] latence negative : horloges incompatibles entre processus")
            _avert_horloge = True
        lat = 0.0
    return lat


class Lecteur:
    """Lit des lignes 'cle=valeur;cle=valeur' sur un socket."""

    def __init__(self, sock):
        self.sock = sock
        self.buf = b""

    def remplir(self):
        try:
            data = self.sock.recv(65536)
        except OSError:
            return False
        if not data:
            return False
        self.buf += data
        return True

    def messages(self):
        while b"\n" in self.buf:
            ligne, self.buf = self.buf.split(b"\n", 1)
            texte = ligne.decode("ascii", "replace")
            yield dict(kv.split("=", 1) for kv in texte.split(";") if "=" in kv)


# ---------------------------------------------------------------- journal
def detail(m):
    t = m.get("type")
    g = m.get
    if t == "RETARD_VOL":
        return "vol=%s retard=%s min pax_corr=%s restant=%s min" % (
            g("vol"), g("retard"), g("nb_corr"), g("restant"))
    if t == "PORTE_HS":
        return "vol=%s porte=%s HS -> deplacement=%s min" % (g("vol"), g("porte"), g("deplac"))
    if t == "FILE_PAX":
        return "vol=%s file=%s pax -> securite=%s min" % (g("vol"), g("file"), g("secu"))
    if t == "EVAL_RISQUE":
        return "vol=%s (evaluation avec tout le contexte)" % g("vol")
    if t == "RISQUE_IA":
        return "vol=%s risque=%.1f %% inference=%s ms" % (
            g("vol"), 100.0 * float(g("risque", "0")), g("t_inf"))
    if t == "DECISION_FINALE":
        return "vol=%s niveau=%s risque=%.1f %% porte=%s pax=%s" % (
            g("vol"), g("niveau"), 100.0 * float(g("risque", "0")), g("porte"), g("pax"))
    return "vol=%s" % g("vol")


def log_msg(sens, autre, m, t_evt, lat=None):
    if m.get("v") != "1":
        return
    l = "" if lat is None else " (lat %.3f ms)" % lat
    journal.append("[%+9.3f ms] B %s %s  %-15s id=%-5s %s%s" % (
        t_evt - float(m.get("t0", "0")), sens, autre, m.get("type"), m.get("id"),
        detail(m), l))


def vider_journal():
    for ligne in journal:
        print(ligne)
    del journal[:]


# ---------------------------------------------------------------- modele
def charger_modele(args):
    """Retourne (fonction_predire, description). Charge le .joblib une fois."""
    if args.formule:
        def predire(x):
            z = (POIDS["intercept"] + POIDS["retard"] * x[0] + POIDS["nb_corr"] * x[1]
                 + POIDS["restant"] * x[2] + POIDS["deplac"] * x[3] + POIDS["secu"] * x[4])
            return 1.0 / (1.0 + math.exp(-z))
        return predire, "formule logistique (poids exacts, sans joblib)"

    chemin = args.modele or os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                         "modele_correspondance.joblib")
    if not os.path.exists(chemin):
        print("ERREUR : modele introuvable : %s" % chemin)
        print("  -> placez modele_correspondance.joblib dans le dossier de ce script,")
        print("     ou lancez avec --modele <chemin>, ou avec --formule (secours).")
        sys.exit(1)
    import joblib
    import numpy as np
    t0 = now_ms()
    modele = joblib.load(chemin)
    t_charge = now_ms() - t0

    def predire(x):
        return float(modele.predict_proba(np.array([x]))[0][1])

    t1 = now_ms()
    predire([20, 35, 39, 16, 4])              # appel d'echauffement
    t_chaud = now_ms() - t1
    return predire, "joblib %s (charge en %.1f ms, 1er appel %.2f ms)" % (
        os.path.basename(chemin), t_charge, t_chaud)


# ---------------------------------------------------------------- reseau
def nodelay(s):
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)


def connecter(port, essais=150):
    for _ in range(essais):
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            s.connect((HOST, port))
            nodelay(s)
            return s
        except OSError:
            s.close()
            time.sleep(0.2)
    print("ERREUR : connexion impossible au port %d (noeud lance ?)" % port)
    sys.exit(1)


def main():
    global recus
    try:
        sys.stdout.reconfigure(line_buffering=True)
    except AttributeError:
        pass

    ap = argparse.ArgumentParser(description="Noeud B - module IA (Milestone 8)")
    ap.add_argument("--formule", action="store_true", help="sans joblib : formule avec les poids")
    ap.add_argument("--modele", help="chemin du fichier .joblib")
    ap.add_argument("--json", action="store_true", help="evenement JSON final (interface web)")
    ap.add_argument("--thr", help="seuils de risque URGENT,WARNING (ex. 0.70,0.40)")
    ap.add_argument("--dl", help="echeances (ignore par B : accepte pour uniformite)")
    args = ap.parse_args()
    if args.thr:
        try:
            SEUILS[0], SEUILS[1] = [float(x) for x in args.thr.split(",")[:2]]
        except ValueError:
            pass

    predire, desc = charger_modele(args)
    print("[B] Modele : %s" % desc)

    print("[B] Connexion a C (port %d) ..." % PORT_C)
    sock_c = connecter(PORT_C)
    envoyer(sock_c, nouveau_message("HELLO"))

    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    if os.name != "nt":
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((HOST, PORT_B))
    srv.listen(4)
    print("[B] En ecoute sur le port %d : attente de A ..." % PORT_B)
    sock_a, _ = srv.accept()
    nodelay(sock_a)
    print("[B] A connecte. Pret (modele en memoire).")

    lecteurs = {sock_a: Lecteur(sock_a), sock_c: Lecteur(sock_c)}
    ctx = {}                  # vol -> contexte (retard, nb_corr, restant, deplac, secu, t0, v)
    etat = {}                 # vol -> risque predit (chaine envoyee)
    decisions = incoherences = 0
    temps_inf = []
    fin = False

    def declencher(vol, t1, lat_decl, t_rx):
        """Predit le risque avec le contexte courant du vol et l'envoie a C."""
        c = ctx[vol]
        x = [c["retard"], c["nb_corr"], c["restant"], c["deplac"], c["secu"]]
        t_a = now_ms()
        risque = predire(x)                               # inference
        t_inf = now_ms() - t_a
        temps_inf.append(t_inf)
        out = nouveau_message(
            "RISQUE_IA", vol=vol, risque="%.4f" % risque, t_inf="%.3f" % t_inf,
            lat_ab="%.3f" % lat_decl, nb_corr="%d" % c["nb_corr"], t0="%.3f" % c["t0"],
            t1="%.3f" % t1, b_rx="%.3f" % t_rx, v=c["v"])
        t_tx = envoyer(sock_c, out)
        etat[vol] = out["risque"]
        log_msg("->", "C", out, t_tx)

    while not fin and lecteurs:
        prets, _, _ = select.select(list(lecteurs), [], [], 0.5)
        for s in prets:
            lecteur = lecteurs[s]
            if not lecteur.remplir():
                del lecteurs[s]
                continue
            for m in lecteur.messages():
                t_rx = now_ms()
                type_ = m.get("type")
                if type_ not in NON_APPLICATIFS:
                    recus += 1

                if type_ == "RETARD_VOL":
                    lat = latence(m, t_rx)
                    t0 = float(m["t0"])
                    ctx[m["vol"]] = {
                        "retard": float(m["retard"]), "nb_corr": float(m["nb_corr"]),
                        "restant": float(m["restant"]), "deplac": float(m["deplac"]),
                        "secu": float(m["secu"]), "t0": t0, "v": m.get("v", "0")}
                    log_msg("<-", "A", m, t_rx, lat)
                    if m.get("eval", "1") == "1":         # mode charge : prediction immediate
                        declencher(m["vol"], t0, lat, t_rx)

                elif type_ == "PORTE_HS" and m.get("vol") in ctx:
                    ctx[m["vol"]]["deplac"] = float(m["deplac"])
                    log_msg("<-", "A", m, t_rx, latence(m, t_rx))

                elif type_ == "FILE_PAX" and m.get("vol") in ctx:
                    ctx[m["vol"]]["secu"] = float(m["secu"])
                    log_msg("<-", "A", m, t_rx, latence(m, t_rx))

                elif type_ == "EVAL_RISQUE" and m.get("vol") in ctx:
                    lat = latence(m, t_rx)
                    log_msg("<-", "A", m, t_rx, lat)
                    declencher(m["vol"], float(m["ts"]), lat, t_rx)

                elif type_ == "DECISION_FINALE":
                    lat = latence(m, t_rx)
                    ok = (etat.get(m["vol"]) == m["risque"]
                          and m["niveau"] == niveau_de(float(m["risque"])))
                    decisions += 1
                    if not ok:
                        incoherences += 1
                    log_msg("<-", "C", m, t_rx, lat)
                    if m.get("v") == "1":
                        journal.append("             B : ETAT %s -> %s, risque %.1f %%, %s, pax %s : %s" % (
                            m["vol"], m["niveau"], 100.0 * float(m["risque"]), m["porte"],
                            m["pax"], "COHERENT" if ok else "INCOHERENT"))
                        vider_journal()

                elif type_ == "FIN_TEST":
                    fin = True

    print("\n===== ETAT FINAL NOEUD B =====")
    print("  predictions effectuees   : %d" % len(temps_inf))
    if temps_inf:
        print("  inference moy / max      : %.3f / %.3f ms" % (
            sum(temps_inf) / len(temps_inf), max(temps_inf)))
    print("  decisions finales recues : %d" % decisions)
    print("  incoherences             : %d" % incoherences)
    print("  messages envoyes / recus : %d / %d" % (envoyes, recus))
    if args.json:
        import json
        print("@EV " + json.dumps({
            "ev": "node_end", "node": "B", "predictions": len(temps_inf),
            "inf_moy": round(sum(temps_inf) / len(temps_inf), 3) if temps_inf else 0.0,
            "inf_max": round(max(temps_inf), 3) if temps_inf else 0.0,
            "decisions": decisions, "incoh": incoherences, "sent": envoyes, "recv": recus,
            "modele": desc}))
        sys.stdout.flush()
    for s in (sock_a, sock_c, srv):
        s.close()


if __name__ == "__main__":
    main()
