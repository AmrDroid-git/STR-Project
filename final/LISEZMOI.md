# AI Smart Airport — Projet Systèmes Temps Réel (INSAT)

Gestion intelligente des correspondances : un système temps réel distribué de 4 nœuds
(vols, IA, ordonnanceur, passagers) qui prédit le risque de correspondance manquée
(modèle de Machine Learning) puis alloue une porte et prend en charge les passagers
dans une échéance de 50 ms pour les cas critiques.

## Démarrage rapide (4 étapes)

1. **Copier le modèle** `modele_correspondance.joblib` dans le dossier `system\`
   (ou le régénérer : `cd ai` puis `python train_model.py`, puis copier le fichier créé dans `system\`).
2. **Compiler** (terminal MSYS2 UCRT64, dans ce dossier) :
   ```bash
   bash build_all.sh
   ```
3. **Vérifier l'environnement** (PowerShell) :
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\setup_check.ps1
   ```
4. **Lancer la démonstration** (PowerShell) :
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\demo_finale.ps1
   ```
   Option 1 = scénario du professeur (retard 25 min, G12 indisponible, file de 150 personnes).

## Prérequis

- Windows 11, PowerShell 5.1 ou plus
- MSYS2 (terminal **UCRT64**) avec `gcc`
- Python 3 avec `numpy`, `joblib`, `scikit-learn` (`pip install numpy joblib scikit-learn`)
- Facultatif : `matplotlib` (graphiques de `bench.py`)

## Contenu du dossier

| Élément | Rôle |
| --- | --- |
| `demo_finale.ps1` | menu de démonstration (4 fenêtres, scénario, mesures, études) |
| `setup_check.ps1` | vérification de l'environnement avant la démonstration |
| `build_all.sh` | compile tous les programmes C |
| `bench.py` | campagne automatique de mesures → `results\bench_<date>\RESULTATS.md` |
| `ai\` | Milestone 2 : `datasetGeneration.py`, `data_correspondances.csv`, `train_model.py`, `predict.py`, `verif_modele.py` |
| `sched\` | Milestones 4 à 6 : `m4_*.c` (synchronisation), `m5_sched.c` + `m5_sweep.py` (RM/DM/EDF), `m6_ai_sched.c` (ordonnancement IA) |
| `system\` | Milestones 7 et 8 : `node_a_vols.c`, `node_b_ia.py`, `node_c_sched.c`, `node_d_passagers.c`, `m8_protocol.h` |
| `results\` | résultats de référence (mesures réelles Windows M7 et M8, sorties M5, balayage de charge) |
| `docs\` | notes de chaque milestone et guide de soutenance (`GUIDE_SOUTENANCE.md`) |

## Les 4 nœuds (lancement manuel possible, 4 terminaux dans `system\`, dans cet ordre)

```powershell
.\node_c_sched.exe            # ordonnanceur (hub) : ia | edf | fifo
python node_b_ia.py           # IA (modèle joblib en mémoire)
.\node_d_passagers.exe        # passagers, bus
.\node_a_vols.exe scenario 25 150     # en dernier : vols, portes, événements
```

Modes du nœud A : `scenario [retard [file]]`, `normal [N]`, `surcharge [N]`, `tout`.

## Dépannage

| Symptôme | Solution |
| --- | --- |
| « l'exécution de scripts est désactivée » | lancer avec `powershell -ExecutionPolicy Bypass -File ...` |
| `bind/listen impossible` | un ancien nœud tourne : fermer les anciennes fenêtres (le menu les arrête tout seul) |
| `libwinpthread-1.dll introuvable` | recompiler avec `build_all.sh` (liaison statique) ou `$env:Path = "C:\msys64\ucrt64\bin;" + $env:Path` |
| `modèle introuvable` | copier `modele_correspondance.joblib` dans `system\` |
| `python` ouvre le Microsoft Store | désactiver l'alias « python.exe » dans Paramètres → Alias d'exécution d'application |
| Pare-feu Windows | autoriser (connexions locales 127.0.0.1 uniquement) |
| Mesures plus lentes que dans le rapport | fermer les autres programmes, brancher le secteur, mode « Performances élevées » |

## Reproduire les résultats

```powershell
python sched\m5_sweep.py          # étude RM/DM/EDF avec balayage de charge (vérifie m5_sched.c)
python bench.py --quick           # mesures du système (environ 1,5 min) ; sans --quick : environ 4 min
```
