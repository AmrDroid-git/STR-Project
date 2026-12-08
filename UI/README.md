# AI Smart Airport - interface web

Page unique pour la demo : reglages (ordonnancement RM/DM/EDF/IA/FIFO, vol, portes, bus, threads...),
bouton Demarrer, schema anime des 4 noeuds, threads dans le temps, portes, bus, resultats, comparaison.
Les 4 noeuds (A, B, C, D) sont les vrais programmes, lances par le serveur Python.

## Lancer (Windows)
1. `pip install -r requirements.txt`
2. Compiler les noeuds C, au choix :
   - terminal MSYS2 UCRT64 : `bash build.sh`
   - ou depuis la page, bouton « Compiler les noeuds » (gcc doit etre dans C:\msys64\ucrt64\bin)
3. Double-clic sur `start.bat` (ou `python backend/server.py`), puis ouvrir http://127.0.0.1:8000

Options : `python backend/server.py --port 8080 --no-browser`

## Structure
- `nodes/` : noeuds C (A, C, D), noeud Python B, modele joblib
- `backend/` : serveur Python (lance les noeuds, API)
- `frontend/` : page web (index.html, css, js)
- `ai/` : donnees et scripts d'entrainement du modele
