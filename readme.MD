# AI Smart Airport

Projet de Systèmes Temps Réel (STR), GL4, INSAT.

Système temps réel distribué qui gère les correspondances aériennes. Un modèle de Machine Learning prédit le risque de correspondance manquée. Le système alloue ensuite une porte et organise la prise en charge des passagers dans les échéances temps réel.

**Groupe :** Slama Amr, Ben Yarou Adem, Ayed AbdelHakim, Djebbi Nadhir
**Classe :** GL4

---

## Principe

Quand un vol est retardé, il faut décider vite quels passagers en correspondance risquent de rater leur vol suivant, puis leur réserver une porte et un bus.

| Niveau de risque | Échéance | Seuil du modèle      |
| ---------------- | -------- | -------------------- |
| URGENT           | 50 ms    | risque ≥ 0,70        |
| WARNING          | 100 ms   | 0,40 ≤ risque < 0,70 |
| NORMAL           | 200 ms   | risque < 0,40        |

Le modèle est une régression logistique : 94,67 % de précision, F1 = 0,947.

## Architecture : 4 nœuds (processus communiquant par sockets TCP)

| Nœud | Fichier              | Rôle                                                               |
| ---- | -------------------- | ------------------------------------------------------------------ |
| A    | `node_a_vols.c`      | Vols, portes, threads d'événements                                 |
| B    | `node_b_ia.py`       | IA : charge le modèle une seule fois, prédit le risque (port 5002) |
| C    | `node_c_sched.c`     | Ordonnanceur central, politiques `ia`, `edf` et `fifo` (port 5003) |
| D    | `node_d_passagers.c` | Passagers, agents, sémaphore des bus                               |

Les messages ont la forme `key=value;...` avec les champs `id`, `type`, `from` et `ts`. Le temps est logique : 1 minute simulée = 20 ms réelles.

Notions mises en œuvre : threads POSIX, mutex, sémaphores, évitement des interblocages (sémaphore avant mutex, jamais deux mutex à la fois, pas de réseau en section critique), ordonnancement RM/DM/EDF.

## Structure du dépôt

```
final/
├── LISEZMOI.md        guide détaillé de lancement
├── build_all.sh       compilation de tout
├── setup_check.ps1    vérification de l'environnement
├── demo_finale.ps1    menu de démonstration
├── bench.py           campagne de mesures automatique
├── ai/                génération des données, entraînement, prédiction
├── sched/             milestones 4 à 6 (synchronisation, ordonnancement)
├── system/            système distribué final (nœuds A, B, C, D)
├── docs/              documentation de chaque milestone
├── reports/           rapport technique
└── results/           résultats mesurés (milestones 5, 7, 8 et bench)
old_steps/             étapes intermédiaires (archive)
```

## Prérequis

- Windows 11 avec PowerShell 5.1 ou plus
- MSYS2 (terminal **UCRT64**) avec `gcc`
- Python 3 avec `numpy`, `joblib` et `scikit-learn` :
  ```
  pip install numpy joblib scikit-learn
  ```

## Lancement rapide

1. **Modèle.** Vérifier que `final/system/modele_correspondance.joblib` est présent. Sinon, le régénérer :
   ```
   cd final/ai
   python train_model.py
   ```
   puis copier le fichier créé dans `final/system/`.
2. **Compiler** (terminal MSYS2 UCRT64, dans `final/`) :
   ```
   bash build_all.sh
   ```
3. **Vérifier l'environnement** (PowerShell, dans `final/`) :
   ```
   powershell -ExecutionPolicy Bypass -File .\setup_check.ps1
   ```
4. **Lancer la démonstration** (PowerShell, dans `final/`) :
   ```
   powershell -ExecutionPolicy Bypass -File .\demo_finale.ps1
   ```
   L'option 1 joue le scénario du professeur : retard de 25 min, porte G12 indisponible, file de 150 personnes.

Pour refaire la campagne de mesures : `python bench.py` dans `final/`.

## Résultats mesurés

- **Scénario du professeur :** réaction du système d'environ 3 ms (63 ms au total, dont 60 ms de temps simulé).
- **Surcharge à 150 vols :** part des échéances URGENT respectées : `ia` 93 %, `edf` 97 %, `fifo` 30 %.
- **300 vols :** durée environ doublée, comportement stable.
- **Intégrité :** 0 message perdu, 0 porte attribuée en double, 0 incohérence.
- **Preuve de concurrence :** 200 conflits sur 200 sans synchronisation, 0 avec mutex.

Détails : `final/results/bench_20261128_164231/RESULTATS.md`.

## Documentation

- **Rapport technique complet :** `final/reports/Rapport_complet_AI_Smart_Airport.pdf`
- **Énoncé :** `final/reports/Enonce.pdf`
- **Description de chaque milestone :** `final/docs/`
- **Guide de lancement détaillé :** `final/LISEZMOI.md`
