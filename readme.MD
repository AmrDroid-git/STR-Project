# AI Smart Airport — Gestion intelligente des correspondances (STR, GL4)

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
├── old_steps/   Étapes intermédiaires du projet
└── readme.MD    Ce fichier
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

**Lancer (Windows, MSYS2 UCRT64) :**

1. `cd UI` puis `pip install -r requirements.txt`
2. Compiler les nœuds : `bash build.sh` (ou bouton « Compiler les nœuds » dans la page).
3. `python backend/server.py`
4. Ouvrir http://127.0.0.1:8000 (autre port : `--port 8080`).

Dans la page : choisir un préréglage (scénario du professeur, rafale de 150 vols, limite à 300 vols)
ou régler à la main, puis **Démarrer**. L'onglet « Comparer les politiques » lance plusieurs politiques
sur la même charge et compare les échéances tenues.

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
