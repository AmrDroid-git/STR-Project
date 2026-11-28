#!/usr/bin/env python3
"""
verif_modele.py - a lancer AVANT le Milestone 7

Verifie que modele_correspondance.joblib se charge, donne les risques
attendus pour les vols du Milestone 6 (TU702, TU703, TU701) et mesure le
temps d'inference d'un appel isole (celui que fera le noeud B).

Utilisation : python verif_modele.py
"""
import os
import sys
import time

import joblib
import numpy as np

import warnings
warnings.filterwarnings("ignore", message="X does not have valid feature names")

CHEMIN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "modele_correspondance.joblib")
if not os.path.exists(CHEMIN):
    print("ERREUR : %s introuvable" % CHEMIN)
    print("-> copiez modele_correspondance.joblib dans le dossier milestone7/")
    sys.exit(1)

t0 = time.perf_counter()
modele = joblib.load(CHEMIN)
print("Modele charge en %.1f ms : %s" % ((time.perf_counter() - t0) * 1000.0, type(modele).__name__))

# retard, nb_corr, temps_restant, deplacement, securite (ordre du modele)
vols = [
    ("TU702 (~20 %)", [10, 25, 35, 10, 5]),
    ("TU703 (~65 %)", [25, 20, 34, 10, 10]),
    ("TU701 M6 (~87 %)", [30, 35, 40, 5, 15]),
    ("TU701 M7 (~87 %)", [20, 35, 39, 16, 4]),
]
for nom, x in vols:
    risque = float(modele.predict_proba(np.array([x]))[0][1])
    print("  %-18s -> risque = %5.1f %%" % (nom, 100.0 * risque))

x = np.array([[20, 35, 39, 16, 4]])
modele.predict_proba(x)                       # echauffement
mesures = []
for _ in range(1000):
    t = time.perf_counter()
    modele.predict_proba(x)
    mesures.append((time.perf_counter() - t) * 1000.0)
mesures.sort()
print("Inference (1000 appels) : moyenne %.3f ms, p99 %.3f ms, max %.3f ms" % (
    sum(mesures) / len(mesures), mesures[989], mesures[-1]))
print("OK : le noeud B peut utiliser ce modele.")
