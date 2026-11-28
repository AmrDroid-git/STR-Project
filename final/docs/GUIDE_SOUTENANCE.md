# Guide de soutenance — AI Smart Airport (1er décembre 2026)

Objectif : une démonstration stable, reproductible, qui affiche les étapes et les décisions,
et des réponses précises aux questions d'évaluation. Les chiffres cités viennent des
exécutions **réelles sous Windows** (`results\M8_resultats_reels_windows.txt`) ; refaire
`bench.py` sur la machine de la soutenance et utiliser ses valeurs si elles diffèrent.

## 1. Répartition suggérée (6 étudiants, environ 12 minutes + questions)

| Qui | Partie | Durée |
| --- | --- | --- |
| Étudiant 1 | Problème, scénario TU701, architecture à 4 nœuds | 1 min 30 |
| Étudiant 2 | Modèle IA : données, régression logistique, 87 %, rôle dans la décision | 1 min 30 |
| Étudiant 3 | Tâches temps réel, threads POSIX, échéances 50/100/200 ms | 1 min 30 |
| Étudiant 4 | Sémaphores et mutex : ressources protégées, preuve 200/200 contre 0/200 | 1 min 30 |
| Étudiant 5 | RM/DM/EDF et ordonnancement intelligent (ia, edf, fifo) | 2 min |
| Étudiant 6 | Distribution, mesures (normal/surcharge), limites, conclusion | 2 min |

Un seul étudiant tient le clavier pendant la démonstration ; les autres commentent.

## 2. Avant le jour J

- **J-2** : `bash build_all.sh`, `setup_check.ps1`, puis `python bench.py` (version complète) ; garder le dossier `results\bench_...` et coller `RESULTATS.md` dans le rapport.
- **J-1** : répéter deux fois la démonstration complète, chronométrée ; vérifier le pare-feu (autoriser une fois) ; sauvegarder le dossier sur une clé USB.
- **1 h avant** : brancher le secteur, mode « Performances élevées », fermer navigateur, antivirus en analyse, messageries ; redémarrer le PC si possible ; lancer `setup_check.ps1` (doit afficher « TOUT EST PRET »).
- **Poste** : une console PowerShell pour A (grande, police lisible), les trois fenêtres C, B, D disposées autour (le menu les ouvre).

## 3. Déroulé de la démonstration

| Min | Action (commande) | Ce qu'on dit | Ce qu'on montre |
| --- | --- | --- | --- |
| 0 | `demo_finale.ps1` → option 1 | « Le professeur choisit le retard et la file. » (25 et 150) | 4 fenêtres s'ouvrent |
| 1 | Lecture de la sortie de A | « Quatre threads se réveillent à 10h05, 10h06, 10h07 et 10h08. » | preuve de concurrence : sans synchro 198-200/200 conflits, avec 0/200 |
| 3 | Chronologie fusionnée | « Voici ce qui se passe, nœud par nœud et thread par thread. » | `sem_trywait`, `mutex`, G12 HS, G15 réservée, bus obtenu |
| 4 | Bloc « TEMPS MESURES » | « 3 ms de réaction pour une échéance de 50 ms. » | 63 ms au total dont 60 simulés |
| 5 | Option 2 (`tout`) ou 3 (`surcharge 150`) | « Maintenant 150 vols en rafale avec des pannes de portes. » | tableau normal / surcharge |
| 7 | Option 4 (politiques) | « Même débit ; l'IA change seulement l'ordre. » | URGENT 94 % (ia) contre 28 % (fifo) |
| 9 | Option 3 avec N = 300 | « On double les événements. » | durée et attente doublent, 0 perte |
| 10 | Option 5 (RM/DM/EDF) | « Sur 1 processeur : RM rate T5, DM et EDF non ; EDF s'effondre en surcharge. » | chronogrammes, balayage |
| 11 | Option 6 (M4) | rappel de la synchronisation | 5/5 conflits puis 0 |
| 12 | Limites | voir section 5 | |

Plan court (6 minutes) : option 1, puis option 4, puis diapositive des limites.

## 4. Chiffres à connaître par cœur

| Sujet | Valeur |
| --- | --- |
| Risque TU701 (retard 20, file 120) | 87,0 % → URGENT ; avec retard 25 et file 150 : 99,4 % |
| Échéances | URGENT 50 ms, WARNING 100 ms, NORMAL 200 ms (depuis l'événement) |
| Réaction du système (10h08 → décision) | 3,05 ms ; total depuis 10h05 : 63,06 ms (dont 60,01 ms de scénario simulé) |
| Inférence du modèle | 0,07 ms en moyenne (0,33 ms dans le scénario) |
| Modèle | régression logistique, 94,7 % d'accuracy, F1 0,947, rappel 96,3 % |
| Normal (20 vols) | 2,90 ms en moyenne, 0 attente de sémaphore |
| Surcharge (150 vols) | 76,42 ms en moyenne (x26), p95 144 ms, débit 986 vols/s |
| Politique ia contre fifo (URGENT) | 27,89 ms contre 76,47 ms ; échéances tenues 47/50 contre 14/50 |
| Contention | portes : 2 sur 162 acquisitions ; bus : 148 attentes (2 bus seulement) |
| Intégrité | 1 542 messages envoyés = 1 542 reçus, 0 doublon, 0 incohérence |
| Ressources protégées | portes : `sem_libres` + `m_portes` ; bus : `sem_bus` (2) + `m_bus` |
| RM / DM / EDF (S2, U = 0,90) | RM 1 raté sur 21 ; DM et EDF 0 ; en surcharge (S3, U = 1,10) : RM 3, DM 2, EDF 5 |
| Fenêtre de C | 4 vols traités en parallèle |

## 5. Questions probables et réponses

**Quelle tâche était critique, quelle deadline ?**
L'allocation d'une porte de repli et la prise en charge des 35 passagers de TU701, classé URGENT : 50 ms après le dernier événement (10h08). Mesuré : 3,05 ms.

**Pourquoi cette tâche avant une autre ?**
Le nœud C applique la politique `ia` : parmi les vols prêts, le risque estimé le plus élevé passe en premier. Les niveaux URGENT, WARNING, NORMAL ont des échéances 50, 100, 200 ms : c'est Deadline Monotonic au niveau des vols. En `fifo`, ce serait l'ordre d'arrivée.

**Quelle ressource était protégée, comment ?**
La table des portes : `sem_libres` (sémaphore compteur = portes libres) donne un jeton avant la recherche, `m_portes` (mutex) protège « chercher et réserver ». Les bus de D : `sem_bus` (2) et `m_bus`. Les sockets : `g_io`.

**Quel temps de réponse global ? Que se passe-t-il si les événements doublent ?**
3,05 ms de réaction (63 ms depuis 10h05, dont 60 simulés). La capacité est fixe (environ 986 vols/s) : doubler les événements double la durée de la rafale et l'attente moyenne, les URGENT passent encore en premier mais plus d'échéances sont manquées ; aucun message n'est perdu.

**Quelles sont les limites ?**
Une seule machine, Windows n'est pas temps réel, traitements simulés par attente active, données synthétiques, nœud B Python en série, hub C unique, priorité IA ≠ garantie, portes jamais libérées.

**Que se passe-t-il sans sémaphore ?**
Deux threads voient la même porte libre et la réservent tous deux : 198 à 200 conflits sur 200 essais (5 sur 5 au Milestone 4). Avec sémaphore et mutex : 0.

**Pourquoi `sem_trywait` et pas `sem_wait` ?**
Un thread ne doit jamais attendre de façon bloquante en tenant ou avant un mutex : s'il n'y a plus de porte libre, la demande est refusée tout de suite. Pas d'attente, donc pas d'interblocage.

**Comment évitez-vous l'interblocage ?**
Le sémaphore est pris avant le mutex et jamais attendu sous un mutex ; aucun thread ne tient deux mutex ; les sections critiques ne font aucune opération réseau. Le seul `sem_wait` bloquant (bus) est pris sans mutex.

**Pourquoi un mutex ET un sémaphore ?**
Le sémaphore compte les ressources disponibles ; le mutex rend la séquence « chercher une porte libre puis la marquer » indivisible.

**Qu'est-ce qui différencie RM, DM, EDF et lequel utilisez-vous ?**
RM : priorité à la période la plus courte ; DM : à l'échéance relative la plus courte ; EDF : à l'échéance absolue la plus proche. Notre ordonnanceur de vols suit DM par niveau (URGENT 50 ms, WARNING 100 ms, NORMAL 200 ms) ; EDF est disponible (`edf`) pour comparer.

**Pourquoi EDF s'effondre-t-il en surcharge ?**
Les jobs en retard monopolisent le processeur et les échéances ratées se propagent à des tâches pourtant critiques (effet domino : T1 et T4 ratent en S3). DM n'abandonne que la tâche IA, la moins critique.

**L'IA garantit-elle une deadline ?**
Non. Elle estime une probabilité et choisit l'ordre ; seule l'analyse d'ordonnancement (charge U ≤ 1) garantit des échéances. En surcharge, 3 vols URGENT sur 50 ratent encore leur échéance de 2,4 ms environ.

**Que se passe-t-il si l'IA se trompe ?**
Un faux négatif (11 sur 297 en test) retarde à tort un vol réellement à risque ; l'ordonnancement garde ses échéances, et le mode `fifo` sert de repli.

**Pourquoi simuler les durées par attente active ?**
`Sleep()` sous Windows a une granularité d'environ 15 ms, trop grossière pour 0,2 à 2 ms ; l'attente active est précise et reproductible. Limite : elle occupe le processeur, donc les mesures dépendent du nombre de cœurs.

**Windows est-il adapté au temps réel ?**
Non, pas de garantie stricte (pas de WCET garanti). Pour un vrai système : Linux PREEMPT_RT ou un RTOS, priorités temps réel, et mesure du WCET sur la cible.

**Pourquoi Python pour le nœud B ?**
scikit-learn et joblib : le modèle est chargé une fois (environ 1 s) puis répond en 0,07 ms. Limite : traitement en série ; sous 100 vols simultanés la latence A vers B monte à 4,5 ms.

**Justifiez Edge et Cloud.**
Le chemin critique (inférence, décision, allocation) est local : une échéance de 50 ms exclut un aller-retour distant. L'entraînement et la génération de données, sans échéance, tournent hors ligne : ce sont notre « Cloud » simulé.

**Pourquoi des sockets TCP et ce format de message ?**
TCP est fiable et ordonné (0 perte mesurée). Chaque message porte `id`, `type`, `from` et `ts`, donc on mesure la latence de chaque saut et on trace l'origine des événements.

**Comment garantissez-vous la cohérence entre nœuds ?**
C diffuse DECISION_FINALE ; A, B et D comparent avec leur état (porte, risque, passagers) et comptent les incohérences : 0 sur 171 vols.

**Pourquoi limiter C à 4 vols en parallèle ?**
Sans fenêtre, tous les vols partiraient d'un coup vers A et D dans l'ordre d'arrivée, et la priorité IA n'aurait aucun effet.

**Où est le goulot ?**
Le nœud C (mono-thread, fenêtre de 4), les deux bus de D (148 attentes sur 150 vols) et le nœud B en série.

**Et sur 4 machines ?**
On remplace 127.0.0.1 par les adresses ; TCP ne change pas ; les latences augmentent et les mesures d'un saut exigent des horloges synchronisées.

## 6. Plan B

| Incident | Réaction |
| --- | --- |
| Port occupé | le menu arrête les anciens nœuds ; sinon fermer les anciennes fenêtres |
| Python ou modèle absent | `setup_check.ps1` l'indique ; sinon montrer `results\M8_resultats_reels_windows.txt` |
| Mesures différentes du rapport | expliquer : machine, nombre de cœurs, attente active ; l'ordre de grandeur et les tendances restent les mêmes |
| Fenêtre bloquée | Ctrl+C dans A, puis relancer l'option du menu |
| Plantage complet | ouvrir `results\bench_...\RESULTATS.md` et le rapport technique |

## 7. Messages à faire passer

1. L'IA **influence** une décision (risque 87 % → URGENT → traité en premier).
2. La synchronisation est **prouvée** (sans : conflits ; avec : 0).
3. L'ordonnanceur **garantit** ; l'IA **aide à décider**.
4. Les limites sont **mesurées et assumées**, pas cachées.
