# AI Smart Airport — Gestion intelligente des correspondances (STR, GL4)

## Lancer l'interface web (démo) — en 4 commandes

Dans un terminal **MSYS2 UCRT64**, depuis le dossier du projet :

```bash
cd UI
pip install -r requirements.txt     # une seule fois
bash build.sh                       # compile les nœuds C (une seule fois)
python backend/server.py            # démarre le serveur
```

Puis ouvrir **http://127.0.0.1:8000** dans le navigateur (autre port : `python backend/server.py --port 8080`).

Dans la page : cliquer sur **Scénario du professeur** (ou _Rafale_ / _Limite système_), puis **Démarrer la simulation**.
L'onglet **Comparer les politiques** lance IA, EDF, DM, RM et FIFO sur la même charge.
Pour arrêter : `Ctrl+C` dans le terminal. Si la page affiche des pastilles rouges, relancer `bash build.sh`
(ou utiliser le bouton « Compiler les nœuds »).

**Prérequis :** Python 3, gcc (MSYS2 UCRT64) et les paquets de `UI/requirements.txt`.

---

Système temps réel distribué qui protège les correspondances des passagers quand un vol est en retard.
Quatre nœuds indépendants communiquent par sockets TCP (127.0.0.1) :

| Nœud                    | Langage | Rôle                                                                                                                                                                                                                      |
| ----------------------- | ------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **A** — Vols & portes   | C       | Source des événements (retard, panne de porte, file de sécurité). Alloue les portes avec des threads, un sémaphore (`sem_libres`) et un mutex (`m_portes`).                                                               |
| **B** — IA              | Python  | Charge le modèle `modele_correspondance.joblib` une seule fois et calcule le risque de correspondance ratée.                                                                                                              |
| **C** — Ordonnanceur    | C       | Chef d'orchestre. Classe le risque (URGENT / WARNING / NORMAL, échéances 50 / 100 / 200 ms), choisit le vol suivant (IA, EDF, DM, RM ou FIFO) et envoie en parallèle une demande de porte à A et une prise en charge à D. |
| **D** — Passagers & bus | C       | Agents (threads) qui prennent en charge les groupes de passagers ; les bus sont un sémaphore compteur (`sem_bus`).                                                                                                        |

## Contenu du dépôt

```
PROJET/
├── UI/          Version avec interface web (pour la démo)
├── Sans_UI/     Version en ligne de commande (jalons, tests, rapport)
├── Rapport.pdf       Rapport du projet
├── Presentation.pptx Présentation (avec la démo)
└── readme.MD         Ce fichier
```

## Version avec interface web — `UI/` (démo)

Une seule page dans le navigateur : réglages (politique d'ordonnancement, vol, portes, bus, threads, échéances,
seuils de risque…), bouton « Démarrer la simulation », schéma animé des 4 nœuds, threads dans le temps,
portes, bus, résultats et comparaison des politiques. Les vrais nœuds A, B, C, D sont lancés par un petit serveur Python.

```
UI/
├── nodes/      nœuds C (A, C, D), nœud Python B, modèle joblib
├── backend/    serveur Python (lance les nœuds, API)
├── frontend/   page web (index.html, css, js)
├── ai/         données et scripts d'entraînement du modèle
├── build.sh    compile les nœuds C
└── requirements.txt
```

Lancement : voir tout en haut de ce fichier.

Dans la page : choisir un préréglage ou régler à la main, puis **Démarrer**.

Note : les nœuds s'exécutent réellement en quelques millisecondes ; la page rejoue ensuite les instants mesurés au ralenti.

## Version en ligne de commande — `Sans_UI/`

Version d'origine (sans interface) : nœuds, ordonnancement, benchmarks, résultats et documentation.
Voir `Sans_UI/LISEZMOI.md` pour la compilation et les scripts de démonstration
(`build_all.sh`, `demo_finale.ps1`, `setup_check.ps1`, `bench.py`).

## Politiques d'ordonnancement (nœud C)

- **IA** : niveau le plus urgent d'abord, puis risque le plus élevé.
- **EDF** : échéance absolue (arrivée + échéance du niveau) la plus proche.
- **DM** : échéance relative la plus courte, égalité départagée par l'arrivée.
- **RM** : période de classe la plus courte (périodes réglables).
- **FIFO** : premier arrivé, premier servi (référence).

## Synchronisation et vérifications

- Portes : `sem_trywait(sem_libres)` avant `pthread_mutex_lock(m_portes)` ; aucune porte attribuée deux fois.
- Bus : `sem_wait(sem_bus)` / `sem_post` ; valeur finale égale à la valeur initiale.
- Preuve de concurrence : 200 essais à 2 threads sur la dernière porte libre — conflits sans synchronisation, 0 avec.
- Aucun vol perdu ni dupliqué (contrôle sur 150 à 300 vols).

## Équipe

Slama Amr · Ben Yarou Adem · Ayed AbdelHakim · Djebbi Nadhir — GL4, Systèmes Temps Réel.
