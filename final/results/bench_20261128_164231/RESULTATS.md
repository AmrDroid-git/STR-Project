# Resultats de la campagne de mesures

Date : 2026-11-28 16:44 - 40 executions en 132 s - modele : `modele_correspondance.joblib`  
Machine : Intel64 Family 6 Model 186 Stepping 2, GenuineIntel, 16 coeurs logiques, Python 3.13.5  

## 1. Scenario du professeur (retard 25 min, G12 HS, file 150) - 5 executions

| Mesure | Moyenne | Minimum | Maximum |
| --- | --- | --- | --- |
| Reaction apres le dernier evenement 10h08 (ms) | 2.984 | 2.929 | 3.036 |
| Evenement initial 10h05 -> decision (ms) | 62.995 | 62.939 | 63.049 |

Risque estime : 99.4 % ; porte choisie : G15 ; echeance de 50 ms respectee dans 5 executions sur 5 ; preuve de concurrence : 192 conflits sur 200 sans synchronisation (moyenne), 0 avec.

## 2. Charge normale contre surcharge (politique ia) - moyenne de 5 executions

| Critere | Normal (20 vols) | Surcharge (150 vols) |
| --- | --- | --- |
| Duree totale (ms) | 477.9 | 159.4 |
| Debit (vols/s) | 42 | 947 |
| Evenement -> decision moyen (ms) | 2.89 | 76.73 |
| Evenement -> decision p95 (ms) | 3.15 | 145.39 |
| Evenement -> decision max (ms) | 3.35 | 150.13 |
| URGENT moyen (ms) | 2.93 | 28.37 |
| WARNING moyen (ms) | 2.85 | 57.23 |
| NORMAL moyen (ms) | 2.87 | 105.22 |
| Mutex des portes : contentions | 0.0 | 3.9 |
| Semaphore des bus : attentes | 0.0 | 127.2 |
| Latence A>B moyenne (ms) | 0.14 | 6.04 |
| Latence C>D moyenne (ms) | 0.04 | 0.03 |
| Inference IA moyenne (ms) | 0.192 | 0.063 |
| Echeances URGENT tenues (%) | 100.0 | 92.2 |
| Echeances WARNING tenues (%) | 100.0 | 100.0 |
| Echeances NORMAL tenues (%) | 100.0 | 100.0 |

## 3. Comparaison des politiques (surcharge, 150 vols) - moyenne de 5 executions

| Mesure | ia | edf | fifo |
| --- | --- | --- | --- |
| Debit (vols/s) | 947 | 983 | 964 |
| URGENT : reponse moyenne (ms) | 28.37 | 28.04 | 77.97 |
| URGENT : reponse maximale (ms) | 53.75 | 51.20 | 146.39 |
| WARNING : reponse moyenne (ms) | 57.23 | 54.17 | 69.00 |
| NORMAL : reponse moyenne (ms) | 105.22 | 105.40 | 77.63 |
| Echeances URGENT tenues (%) | 92.2 | 97.2 | 29.6 |
| Echeances WARNING tenues (%) | 100.0 | 100.0 | 73.3 |
| Echeances NORMAL tenues (%) | 100.0 | 100.0 | 100.0 |

## 4. Montee en charge : que se passe-t-il quand le nombre d'evenements double ? (politique ia)

| Vols | Duree (ms) | Debit (vols/s) | Attente moy (ms) | p95 (ms) | URGENT moy (ms) | URGENT tenues (%) | NORMAL tenues (%) | Attentes bus |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 25 | 31.8 | 812 | 14.04 | 24.73 | 7.45 | 100.0 | 100.0 | 21 |
| 50 | 69.8 | 801 | 26.81 | 49.08 | 10.10 | 100.0 | 100.0 | 45 |
| 100 | 102.3 | 977 | 51.98 | 98.02 | 18.86 | 100.0 | 100.0 | 95 |
| 150 | 159.4 | 947 | 76.73 | 145.39 | 28.37 | 92.2 | 100.0 | 127 |
| 300 | 303.8 | 987 | 151.18 | 288.10 | 51.83 | 48.3 | 43.6 | 281 |

Passage de 150 a 300 vols : duree x1.91, attente moyenne x1.97, debit x1.04.

## 5. Controles d'integrite sur toute la campagne (40 executions)

| Controle | Resultat |
| --- | --- |
| Messages perdus (decisions manquantes) | 0 |
| Portes attribuees deux fois | 0 |
| Incoherences de porte | 0 |
| Executions avec invariant semaphore = portes libres viole | 0 |
| Executions interrompues ou en erreur | 0 |
