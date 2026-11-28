#!/usr/bin/env python3
"""
m5_sweep.py - Milestone 5 (complement) : balayage de charge RM / DM / EDF

Reproduit EXACTEMENT le simulateur de m5_sched.c (1 tick = 1 ms, processeur
unique, preemptif, un job en retard continue de s'executer, simulation sur
1 hyperperiode, egalite : job le plus ancien puis tache de plus petit indice)
et fait varier la charge, comme le demande l'enonce du Milestone 5
("augmenter la charge et observer le comportement").

Utilisation :
  python m5_sweep.py             # verification (S0..S3) + 2 balayages
  python m5_sweep.py --csv       # ecrit aussi ../results/m5_sweep.csv
"""
import csv
import os
import sys
from math import gcd

RM, DM, EDF = 0, 1, 2
POLS = ("RM", "DM", "EDF")


def hyperperiode(tasks):
    h = 1
    for _, c, t, d in tasks:
        h = h // gcd(h, t) * t
    return h


def simuler(tasks, pol):
    """tasks = [(nom, C, T, D)]. Retourne (rates_par_tache, jobs_par_tache)."""
    H = hyperperiode(tasks)
    jobs = []                         # [tache, release, deadline, reste, rate]
    rates = [0] * len(tasks)
    total = [0] * len(tasks)

    def cle(j):
        _, _, t, d = tasks[j[0]]
        return t if pol == RM else (d if pol == DM else j[2])

    def prio(a, b):
        ka, kb = cle(a), cle(b)
        if ka != kb:
            return ka < kb
        if a[1] != b[1]:
            return a[1] < b[1]
        return a[0] < b[0]

    def marquer(t):
        for j in jobs:
            if not j[4] and j[3] > 0 and j[2] <= t:
                j[4] = 1
                rates[j[0]] += 1

    for t in range(H):
        marquer(t)
        for i, (_, c, per, d) in enumerate(tasks):
            if t % per == 0:
                jobs.append([i, t, t + d, c, 0])
                total[i] += 1
        best = None
        for j in jobs:
            if j[3] > 0 and (best is None or prio(j, best)):
                best = j
        if best is not None:
            best[3] -= 1
    marquer(H)
    return rates, total


def resume(tasks):
    U = sum(c / t for _, c, t, _ in tasks)
    out = {}
    for p in (RM, DM, EDF):
        r, tot = simuler(tasks, p)
        out[p] = (sum(r), sum(tot), r)
    return U, out


S = {
    "S0": [("T1", 2, 5, 5), ("T4", 2, 10, 10), ("T5", 2, 20, 4)],
    "S1": [("T1", 5, 20, 20), ("T3", 15, 100, 100), ("T4", 10, 40, 40), ("T5", 2, 50, 50)],
    "S2": [("T1", 5, 20, 20), ("T3", 30, 100, 100), ("T4", 10, 40, 40), ("T5", 5, 50, 10)],
    "S3": [("T1", 5, 20, 20), ("T3", 50, 100, 100), ("T4", 10, 40, 40), ("T5", 5, 50, 10)],
}
# Resultats de m5_sched.c (deadlines ratees / jobs) : RM, DM, EDF
ATTENDU = {"S0": ((1, 7), (0, 7), (0, 7)), "S1": ((0, 21), (0, 21), (0, 21)),
           "S2": ((1, 21), (0, 21), (0, 21)), "S3": ((3, 21), (2, 21), (5, 21))}


def verifier():
    print("=== VERIFICATION : ce simulateur redonne-t-il les resultats de m5_sched.c ? ===")
    ok = True
    for nom, tasks in S.items():
        U, res = resume(tasks)
        mes = tuple((res[p][0], res[p][1]) for p in (RM, DM, EDF))
        bon = mes == ATTENDU[nom]
        ok = ok and bon
        print("  %s  U=%.2f  RM %d/%d  DM %d/%d  EDF %d/%d   -> %s" % (
            nom, U, mes[0][0], mes[0][1], mes[1][0], mes[1][1], mes[2][0], mes[2][1],
            "identique a m5_sched.c" if bon else "DIFFERENT !"))
    return ok


def ligne(tag, U, res, tasks):
    cells = []
    for p in (RM, DM, EDF):
        r, tot, par = res[p]
        cells.append("%2d/%-3d %5.1f%%" % (r, tot, 100.0 * (tot - r) / tot))
    det = []
    for p_, p in zip(POLS, (RM, DM, EDF)):
        par = res[p][2]
        liste = ",".join("%s x%d" % (tasks[i][0], par[i]) for i in range(len(tasks)) if par[i]) or "-"
        det.append("%s: %s" % (p_, liste))
    print(" %-10s | %.2f | %s | %s | %s | %s" % (tag, U, cells[0], cells[1], cells[2], " ; ".join(det)))


def balayage(csvw):
    print("\n=== BALAYAGE 1 : on augmente le temps de calcul de T3 (IA) de 15 a 50 ms ===")
    print("    T1(5,20,20)  T3(C3,100,100)  T4(10,40,40)  T5(5,50,10)   hyperperiode 200 ms")
    print(" %-10s |  U   | RM            | DM            | EDF           | taches en echec" % "C3")
    for c3 in range(15, 55, 5):
        tasks = [("T1", 5, 20, 20), ("T3", c3, 100, 100), ("T4", 10, 40, 40), ("T5", 5, 50, 10)]
        U, res = resume(tasks)
        ligne("C3 = %d" % c3, U, res, tasks)
        if csvw:
            csvw.writerow(["balayage_C3", c3, "%.3f" % U] + [x for p in (RM, DM, EDF) for x in (res[p][0], res[p][1])])

    print("\n=== BALAYAGE 2 : on rend les alertes T5 plus frequentes (periode de 50 a 10 ms) ===")
    print("    T1(5,20,20)  T3(30,100,100)  T4(10,40,40)  T5(5,T5,10)   hyperperiode 200 ms")
    print(" %-10s |  U   | RM            | DM            | EDF           | taches en echec" % "T5 periode")
    for t5 in (50, 40, 25, 20, 10):
        tasks = [("T1", 5, 20, 20), ("T3", 30, 100, 100), ("T4", 10, 40, 40), ("T5", 5, t5, 10)]
        U, res = resume(tasks)
        ligne("T5 = %d" % t5, U, res, tasks)
        if csvw:
            csvw.writerow(["balayage_T5", t5, "%.3f" % U] + [x for p in (RM, DM, EDF) for x in (res[p][0], res[p][1])])


if __name__ == "__main__":
    ok = verifier()
    w = None
    f = None
    if "--csv" in sys.argv:
        res_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "results")
        os.makedirs(res_dir, exist_ok=True)
        f = open(os.path.join(res_dir, "m5_sweep.csv"), "w", newline="")
        w = csv.writer(f)
        w.writerow(["etude", "parametre", "U", "RM_rates", "RM_jobs", "DM_rates", "DM_jobs", "EDF_rates", "EDF_jobs"])
    balayage(w)
    if f:
        f.close()
        print("\n(ecrit : results/m5_sweep.csv)")
    sys.exit(0 if ok else 1)
